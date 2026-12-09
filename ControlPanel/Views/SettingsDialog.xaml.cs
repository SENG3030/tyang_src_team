using ControlPanel.Service;
using System;
using System.Globalization;
using System.Linq;
using Windows.UI.Xaml;
using Windows.UI.Xaml.Controls;

namespace ControlPanel.Views;

public sealed partial class SettingsDialog : ContentDialog
{
    private readonly AppSettings _original;

    public AppSettings? Result { get; private set; }

    public SettingsDialog(AppSettings current)
    {
        InitializeComponent();
        _original = current;

        HostBox.Text = current.Host;
        PortBox.Text = current.Port.ToString(CultureInfo.InvariantCulture);
        UsernameBox.Text = current.Username;
        PasswordInput.Password = current.Password;
        ConnectOnStartupBox.IsChecked = current.ConnectOnStartup;
        NamespaceBox.Text = current.Namespace;
        ControllerBox.Text = current.ControllerId;
        DiscoveryBox.Text = current.DiscoveryFilter;
        // UWP TextBox uses '\r' as its line separator.
        DevicesBox.Text = string.Join("\r", current.Devices);
        DefaultsBox.Text = current.FormatDefaults("\r");
    }

    private void OnPrimaryButtonClick(ContentDialog sender, ContentDialogButtonClickEventArgs args)
    {
        var error = TryBuild(out var settings);
        if (error is not null)
        {
            ErrorText.Text = error;
            ErrorText.Visibility = Visibility.Visible;
            args.Cancel = true;
            return;
        }
        Result = settings;
    }

    private string? TryBuild(out AppSettings settings)
    {
        settings = _original.Clone();

        settings.Host = HostBox.Text.Trim();
        if (settings.Host.Length == 0)
            return "Host is required.";

        if (!SettingsStore.TryParsePort(PortBox.Text, out var port))
            return "Port must be a number between 1 and 65535.";
        settings.Port = port;

        settings.Username = UsernameBox.Text.Trim();
        if (settings.Username.Length == 0)
            return "Username is required.";

        settings.Password = PasswordInput.Password;
        if (settings.Password.Length == 0)
            return "Password is required.";

        settings.ConnectOnStartup = ConnectOnStartupBox.IsChecked == true;

        settings.Namespace = TopicRules.NormalizeNamespace(NamespaceBox.Text);
        if (settings.Namespace.Length == 0 || TopicRules.CheckFilterSyntax(settings.Namespace.TrimEnd('/')) is not null
            || settings.Namespace.Contains('+') || settings.Namespace.Contains('#'))
            return "Namespace must be a plain topic prefix such as SENG3030/Wednesday/ (no wildcards).";

        settings.ControllerId = ControllerBox.Text.Trim();
        if (!TopicRules.IsValidId(settings.ControllerId))
            return "Controller ID must be a single topic level (no '/', '+', '#' or spaces).";

        settings.DiscoveryFilter = DiscoveryBox.Text.Trim();
        if (TopicRules.CheckFilterSyntax(settings.DiscoveryFilter) is { } discoveryError)
            return $"Discovery filter: {discoveryError}";

        var devices = DevicesBox.Text
            .Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries)
            .Select(d => d.Trim())
            .Where(d => d.Length > 0)
            .ToList();
        if (devices.Count == 0)
            return "Add at least one display device.";
        if (devices.FirstOrDefault(d => !TopicRules.IsValidId(d)) is { } badDevice)
            return $"Device ID \"{badDevice}\" must be a single topic level (no '/', '+', '#' or spaces).";
        if (devices.Distinct(StringComparer.Ordinal).Count() != devices.Count)
            return "Device IDs must be unique.";
        settings.Devices = devices;

        if (AppSettings.TryParseDefaults(DefaultsBox.Text, devices, settings.Namespace, out var defaults) is { } defaultsError)
            return defaultsError;
        settings.DefaultSubscriptions = defaults;

        return null;
    }
}
