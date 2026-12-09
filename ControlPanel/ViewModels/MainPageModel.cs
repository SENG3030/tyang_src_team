using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using ControlPanel.Service;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Diagnostics;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Windows.UI.Core;
using Windows.UI.Xaml;
using Windows.UI.Xaml.Controls;

namespace ControlPanel.ViewModels;

public enum ConnectionState
{
    Disconnected,
    Connecting,
    Connected,
    Reconnecting,
}

public sealed partial class MainPageModel : ObservableObject
{
    private const int MaxLogLines = 500;
    private static readonly TimeSpan FlushInterval = TimeSpan.FromMilliseconds(250);
    private static readonly TimeSpan MaxReconnectDelay = TimeSpan.FromSeconds(30);

    private readonly MqttService _mqtt = new();
    private readonly CoreDispatcher _dispatcher;
    private readonly DispatcherTimer _flushTimer;

    // Filled on MQTTnet threads, drained on the UI thread by _flushTimer (throttling).
    private readonly ConcurrentQueue<(string Topic, byte[] Payload)> _incoming = new();
    private readonly Dictionary<string, TopicSample> _latest = new(StringComparer.Ordinal);
    private readonly Dictionary<string, List<string>> _tracked = new(StringComparer.Ordinal);

    private AppSettings _settings;
    private TopicTree? _tree;
    private CancellationTokenSource _connectCts = new();
    private bool _wantConnected;
    private string? _selectedPath;
    private int _rateCount;
    private DateTime _rateWindowStart = DateTime.UtcNow;
    private double _messagesPerSecond;

    private readonly record struct TopicSample(string Preview, DateTime Time);

    public ObservableCollection<string> Devices { get; } = [];
    public ObservableCollection<string> ActiveFilters { get; } = [];
    public ObservableCollection<string> LogLines { get; } = [];

    /// <summary>A copy for the settings dialog to edit.</summary>
    public AppSettings CurrentSettings => _settings.Clone();

    /// <summary>True when the broker password has never been entered.</summary>
    public bool NeedsSetup => string.IsNullOrEmpty(_settings.Password);

    [ObservableProperty]
    [NotifyCanExecuteChangedFor(nameof(ConnectCommand))]
    [NotifyCanExecuteChangedFor(nameof(DisconnectCommand))]
    [NotifyCanExecuteChangedFor(nameof(SubscribeCommand))]
    [NotifyCanExecuteChangedFor(nameof(UnsubscribeCommand))]
    [NotifyCanExecuteChangedFor(nameof(UnsubscribeSelectedCommand))]
    [NotifyCanExecuteChangedFor(nameof(ApplyDefaultsCommand))]
    [NotifyCanExecuteChangedFor(nameof(ApplyDefaultsAllCommand))]
    public partial ConnectionState State { get; set; }

    [ObservableProperty]
    public partial string StatusText { get; set; }

    [ObservableProperty]
    public partial string IdentityText { get; set; }

    [ObservableProperty]
    [NotifyCanExecuteChangedFor(nameof(SubscribeCommand))]
    [NotifyCanExecuteChangedFor(nameof(UnsubscribeCommand))]
    [NotifyCanExecuteChangedFor(nameof(UnsubscribeSelectedCommand))]
    [NotifyCanExecuteChangedFor(nameof(ApplyDefaultsCommand))]
    [NotifyCanExecuteChangedFor(nameof(ForgetTrackedCommand))]
    public partial string? SelectedDevice { get; set; }

    [ObservableProperty]
    [NotifyCanExecuteChangedFor(nameof(UnsubscribeSelectedCommand))]
    public partial string? SelectedActiveFilter { get; set; }

    [ObservableProperty]
    public partial string FilterText { get; set; }

    [ObservableProperty]
    public partial string FilterInfo { get; set; }

    [ObservableProperty]
    [NotifyCanExecuteChangedFor(nameof(SubscribeCommand))]
    [NotifyCanExecuteChangedFor(nameof(UnsubscribeCommand))]
    public partial bool FilterIsValid { get; set; }

    [ObservableProperty]
    public partial bool FilterHasError { get; set; }

    [ObservableProperty]
    public partial string ActiveHeader { get; set; }

    [ObservableProperty]
    public partial string TopicStats { get; set; }

    [ObservableProperty]
    public partial string SelectedTopicPath { get; set; }

    [ObservableProperty]
    public partial string SelectedTopicDetail { get; set; }

    public MainPageModel()
    {
        _dispatcher = Window.Current.Dispatcher;
        _settings = SettingsStore.Load();

        State = ConnectionState.Disconnected;
        StatusText = "Disconnected";
        IdentityText = string.Empty;
        FilterInfo = string.Empty;
        ActiveHeader = string.Empty;
        TopicStats = "Not connected";
        SelectedTopicPath = "Select a node in the tree";
        SelectedTopicDetail = string.Empty;
        FilterText = string.Empty;

        _mqtt.MessageReceived += (topic, payload) => _incoming.Enqueue((topic, payload));
        _mqtt.Disconnected += OnMqttDisconnected;

        _flushTimer = new DispatcherTimer { Interval = FlushInterval };
        _flushTimer.Tick += (_, _) => FlushIncoming();

        ApplySettingsToUi();
    }

    /// <summary>Called by the page once its TreeView exists.</summary>
    public void AttachTree(IList<TreeViewNode> roots)
    {
        _tree = new TopicTree(roots);
        _flushTimer.Start();
    }

    /// <summary>Called once when the page has loaded.</summary>
    public async Task StartAsync()
    {
        Log("INFO", $"Settings loaded: {_settings.Devices.Count} display device(s), controller {_settings.ControllerId}.");
        if (NeedsSetup)
        {
            Log("WARN", "No broker password saved yet. Enter it in Settings.");
            return;
        }
        if (_settings.ConnectOnStartup)
            await ConnectAsync();
    }

    public async Task ApplySettingsAsync(AppSettings settings)
    {
        var mustReconnect = State != ConnectionState.Disconnected && !settings.SameConnectionAs(_settings);
        _settings = settings;
        SettingsStore.Save(settings);
        ApplySettingsToUi();
        Log("INFO", "Settings saved.");

        if (mustReconnect)
        {
            Log("INFO", "Connection settings changed; reconnecting.");
            await DisconnectAsync();
            await ConnectAsync();
        }
    }

    /// <summary>Called when a tree node is invoked.</summary>
    public void SelectTopicPath(string path)
    {
        _selectedPath = path;
        SelectedTopicPath = path;
        FilterText = path + "/#";
        UpdateSelectedDetail();
    }

    // ---------------------------------------------------------------- connection

    private bool CanConnect() => State == ConnectionState.Disconnected;

    [RelayCommand(CanExecute = nameof(CanConnect))]
    private async Task ConnectAsync()
    {
        if (NeedsSetup)
        {
            Log("WARN", "No broker password saved. Open Settings and enter it first.");
            return;
        }

        _wantConnected = true;
        _connectCts = new CancellationTokenSource();
        await ConnectLoopAsync(retry: false, _connectCts.Token);
    }

    private bool CanDisconnect() => State != ConnectionState.Disconnected;

    [RelayCommand(CanExecute = nameof(CanDisconnect))]
    private async Task DisconnectAsync()
    {
        _wantConnected = false;
        _connectCts.Cancel();
        try
        {
            await _mqtt.DisconnectAsync();
        }
        catch (Exception ex)
        {
            Log("WARN", $"Disconnect: {ex.Message}");
        }
        SetState(ConnectionState.Disconnected, "Disconnected");
        Log("INFO", "Disconnected.");
    }

    /// <summary>A manual connect makes one attempt; after a lost connection it keeps retrying
    /// with exponential back-off until it succeeds or the user presses Disconnect.</summary>
    private async Task ConnectLoopAsync(bool retry, CancellationToken ct)
    {
        var delay = TimeSpan.FromSeconds(2);
        while (!ct.IsCancellationRequested)
        {
            SetState(retry ? ConnectionState.Reconnecting : ConnectionState.Connecting,
                     $"Connecting to {_settings.Host}…");
            try
            {
                var clientId = $"control-panel-{_settings.ControllerId}-{Guid.NewGuid().ToString("N")[..6]}";
                await _mqtt.ConnectAsync(
                    new MqttSettings(_settings.Host, _settings.Port, _settings.Username, _settings.Password, clientId), ct);
                await _mqtt.SubscribeAsync(_settings.DiscoveryFilter, ct);

                SetState(ConnectionState.Connected, $"Connected as {_settings.Username}");
                Log("INFO", $"Connected to {_settings.Host}:{_settings.Port}. Discovering topics under {_settings.DiscoveryFilter}");
                return;
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested)
            {
                break;
            }
            catch (Exception ex)
            {
                Log("ERR", $"Connect failed: {ex.Message}");
            }

            if (!retry)
                break;

            SetState(ConnectionState.Reconnecting, $"Retrying in {delay.TotalSeconds:0} s…");
            try
            {
                await Task.Delay(delay, ct);
            }
            catch (OperationCanceledException)
            {
                break;
            }
            delay = TimeSpan.FromSeconds(Math.Min(delay.TotalSeconds * 2, MaxReconnectDelay.TotalSeconds));
        }

        if (!ct.IsCancellationRequested)
            _wantConnected = false;
        SetState(ConnectionState.Disconnected, "Disconnected");
    }

    // MQTTnet worker thread.
    private void OnMqttDisconnected(bool wasConnected, string reason)
    {
        if (!wasConnected)
            return; // a failed connect attempt; ConnectLoopAsync reports it

        _ = _dispatcher.RunAsync(CoreDispatcherPriority.Normal, () =>
        {
            if (!_wantConnected)
                return; // user pressed Disconnect

            Log("WARN", $"Connection lost: {reason}");
            _ = ConnectLoopAsync(retry: true, _connectCts.Token);
        });
    }

    private void SetState(ConnectionState state, string text)
    {
        State = state;
        StatusText = text;
        if (state != ConnectionState.Connected)
            TopicStats = _tree is null || _tree.TopicCount == 0 ? "Not connected" : $"{_tree.TopicCount} topics · offline";
    }

    // ---------------------------------------------------------------- subscriptions

    private bool CanSendFilter() => State == ConnectionState.Connected && SelectedDevice is not null && FilterIsValid;

    [RelayCommand(CanExecute = nameof(CanSendFilter))]
    private async Task SubscribeAsync()
    {
        var device = SelectedDevice!;
        var filter = FilterText.Trim();
        var error = TopicRules.ValidateDeviceFilter(filter, _settings.Namespace);
        if (error is not null)
        {
            Log("WARN", error);
            return;
        }

        var list = Tracked(device);
        var alreadyActive = list.Contains(filter);
        if (alreadyActive)
        {
            Log("INFO", $"{filter} is already active on {device}; sending again (the device will report UNCHANGED).");
        }
        else if (list.Count >= TopicRules.MaxFiltersPerDevice)
        {
            Log("WARN", $"{device} already has {TopicRules.MaxFiltersPerDevice} filters. Unsubscribe one first.");
            return;
        }

        if (await SendControlAsync(device, TopicRules.SubscribeAction, filter) && !alreadyActive)
        {
            list.Add(filter);
            SaveTracked(device);
        }
    }

    [RelayCommand(CanExecute = nameof(CanSendFilter))]
    private async Task UnsubscribeAsync()
    {
        var device = SelectedDevice!;
        var filter = FilterText.Trim();
        if (!Tracked(device).Contains(filter))
            Log("WARN", $"{filter} is not in the panel's list for {device}. Sending anyway; the device only removes an exact match.");

        await UnsubscribeFilterAsync(device, filter);
    }

    private bool CanUnsubscribeSelected()
        => State == ConnectionState.Connected && SelectedDevice is not null && SelectedActiveFilter is not null;

    [RelayCommand(CanExecute = nameof(CanUnsubscribeSelected))]
    private async Task UnsubscribeSelectedAsync()
        => await UnsubscribeFilterAsync(SelectedDevice!, SelectedActiveFilter!);

    private async Task UnsubscribeFilterAsync(string device, string filter)
    {
        if (await SendControlAsync(device, TopicRules.UnsubscribeAction, filter) && Tracked(device).Remove(filter))
            SaveTracked(device);
    }

    private bool CanApplyDefaults() => State == ConnectionState.Connected && SelectedDevice is not null;

    [RelayCommand(CanExecute = nameof(CanApplyDefaults))]
    private async Task ApplyDefaultsAsync() => await ApplyDefaultsToAsync(SelectedDevice!);

    private bool CanApplyDefaultsAll() => State == ConnectionState.Connected;

    [RelayCommand(CanExecute = nameof(CanApplyDefaultsAll))]
    private async Task ApplyDefaultsAllAsync()
    {
        foreach (var device in _settings.Devices)
            await ApplyDefaultsToAsync(device);
    }

    private async Task ApplyDefaultsToAsync(string device)
    {
        var defaults = _settings.DefaultsFor(device);
        if (defaults.Count == 0)
        {
            Log("INFO", $"No default subscriptions configured for {device}.");
            return;
        }

        var list = Tracked(device);
        int sent = 0, skipped = 0;
        foreach (var filter in defaults)
        {
            if (list.Contains(filter))
            {
                skipped++;
                continue;
            }
            if (list.Count >= TopicRules.MaxFiltersPerDevice)
            {
                Log("WARN", $"{device} reached {TopicRules.MaxFiltersPerDevice} filters; remaining defaults were not sent.");
                break;
            }
            if (await SendControlAsync(device, TopicRules.SubscribeAction, filter))
            {
                list.Add(filter);
                sent++;
            }
        }
        SaveTracked(device);
        Log("INFO", $"Defaults for {device}: {sent} sent, {skipped} already active.");
    }

    private bool CanForgetTracked() => SelectedDevice is not null;

    /// <summary>The device starts with no data subscriptions after a reboot, so the panel's
    /// list must be cleared to stay in sync.</summary>
    [RelayCommand(CanExecute = nameof(CanForgetTracked))]
    private void ForgetTracked()
    {
        var device = SelectedDevice!;
        Tracked(device).Clear();
        SaveTracked(device);
        Log("INFO", $"Cleared the panel's list for {device} (use this after the device reboots).");
    }

    private async Task<bool> SendControlAsync(string device, string action, string filter)
    {
        var topic = TopicRules.ControlTopic(_settings.Namespace, _settings.ControllerId, device, action);
        try
        {
            await _mqtt.PublishAsync(topic, filter);
            Log("SEND", $"{topic}  ←  {filter}");
            return true;
        }
        catch (Exception ex)
        {
            Log("ERR", $"Could not send {action} to {device}: {ex.Message}");
            return false;
        }
    }

    private List<string> Tracked(string device)
    {
        if (!_tracked.TryGetValue(device, out var list))
            _tracked[device] = list = SettingsStore.LoadTracked(device);
        return list;
    }

    private void SaveTracked(string device)
    {
        SettingsStore.SaveTracked(device, Tracked(device));
        if (device == SelectedDevice)
            RefreshActiveFilters();
    }

    // ---------------------------------------------------------------- UI state

    partial void OnSelectedDeviceChanged(string? value) => RefreshActiveFilters();

    partial void OnFilterTextChanged(string value) => ValidateFilterText();

    private void ApplySettingsToUi()
    {
        IdentityText = $"Controller {_settings.ControllerId}   ·   Namespace {_settings.Namespace}   ·   {_settings.Host}:{_settings.Port}";

        var previous = SelectedDevice;
        Devices.Clear();
        foreach (var device in _settings.Devices)
            Devices.Add(device);
        SelectedDevice = previous is not null && Devices.Contains(previous)
            ? previous
            : Devices.Count > 0 ? Devices[0] : null;

        RefreshActiveFilters();
        ValidateFilterText();
    }

    private void RefreshActiveFilters()
    {
        ActiveFilters.Clear();
        if (SelectedDevice is null)
        {
            ActiveHeader = "Select a display device";
            return;
        }

        var list = Tracked(SelectedDevice);
        foreach (var filter in list)
            ActiveFilters.Add(filter);
        ActiveHeader = $"Active on {SelectedDevice}  ({list.Count}/{TopicRules.MaxFiltersPerDevice})";
    }

    private void ValidateFilterText()
    {
        var filter = (FilterText ?? string.Empty).Trim();
        if (filter.Length == 0)
        {
            FilterIsValid = false;
            FilterHasError = false;
            FilterInfo = "Pick a node in the tree or type a filter.";
            return;
        }

        var error = TopicRules.ValidateDeviceFilter(filter, _settings.Namespace);
        FilterIsValid = error is null;
        FilterHasError = error is not null;
        FilterInfo = error ?? $"{Encoding.UTF8.GetByteCount(filter)}/{TopicRules.MaxFilterBytes} bytes · valid";
    }

    // UI thread (DispatcherTimer).
    private void FlushIncoming()
    {
        if (_tree is null)
            return;

        var count = 0;
        var newTopics = 0;
        var ownControlPrefix = _settings.Namespace + _settings.ControllerId + "/";
        while (_incoming.TryDequeue(out var message))
        {
            count++;
            if (TopicRules.IsControlTopic(message.Topic))
            {
                // Our own commands come back because we subscribe to the whole namespace;
                // that confirms the broker accepted and routed them.
                if (message.Topic.StartsWith(ownControlPrefix, StringComparison.Ordinal))
                    Log("ECHO", $"Broker relayed {message.Topic}");
                continue;
            }

            if (_tree.Add(message.Topic))
                newTopics++;
            _latest[message.Topic] = new TopicSample(TopicRules.Preview(message.Topic, message.Payload), DateTime.Now);
        }

        _rateCount += count;
        var elapsed = DateTime.UtcNow - _rateWindowStart;
        if (elapsed.TotalSeconds >= 1)
        {
            _messagesPerSecond = _rateCount / elapsed.TotalSeconds;
            _rateCount = 0;
            _rateWindowStart = DateTime.UtcNow;
        }

        if (newTopics > 0)
            Log("INFO", $"Discovered {newTopics} new topic(s); {_tree.TopicCount} in total.");
        if (State == ConnectionState.Connected)
            TopicStats = $"{_tree.TopicCount} topics · {_messagesPerSecond:0} msg/s";
        if (count > 0 && _selectedPath is not null)
            UpdateSelectedDetail();
    }

    private void UpdateSelectedDetail()
    {
        if (_selectedPath is null || _tree is null)
            return;

        SelectedTopicDetail = _latest.TryGetValue(_selectedPath, out var sample)
            ? $"Last value at {sample.Time:HH:mm:ss}:  {sample.Preview}"
            : $"{_tree.CountUnder(_selectedPath)} topic(s) under this node";
    }

    // ---------------------------------------------------------------- log

    [RelayCommand]
    private void ClearLog() => LogLines.Clear();

    private void Log(string level, string text)
    {
        var line = $"{DateTime.Now:HH:mm:ss}  {level,-4}  {text}";
        Debug.WriteLine(line);
        if (_dispatcher.HasThreadAccess)
            AppendLog(line);
        else
            _ = _dispatcher.RunAsync(CoreDispatcherPriority.Normal, () => AppendLog(line));
    }

    private void AppendLog(string line)
    {
        LogLines.Insert(0, line); // newest first
        while (LogLines.Count > MaxLogLines)
            LogLines.RemoveAt(LogLines.Count - 1);
    }
}
