using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Windows.Security.Credentials;
using Windows.Storage;

namespace ControlPanel.Service;

public sealed class AppSettings
{
    public string Host { get; set; } = "p07da41d.ala.us-east-1.emqxsl.com";
    public int Port { get; set; } = 8883;
    public string Username { get; set; } = "tyang2896";
    public string Password { get; set; } = string.Empty;
    public bool ConnectOnStartup { get; set; }

    /// <summary>Always ends with '/', e.g. "SENG3030/Wednesday/".</summary>
    public string Namespace { get; set; } = "SENG3030/Wednesday/";

    /// <summary>Must match subscription_config::controllerId in the firmware.</summary>
    public string ControllerId { get; set; } = "tyang2896";

    /// <summary>Filter the panel itself subscribes to in order to discover topics (CP3).</summary>
    public string DiscoveryFilter { get; set; } = "SENG3030/#";

    public List<string> Devices { get; set; } = ["delibe0152", "tyang2896", "zdong3119"];

    /// <summary>Device ID -> filters applied by "Apply defaults".</summary>
    public Dictionary<string, List<string>> DefaultSubscriptions { get; set; } = new(StringComparer.Ordinal);

    public static AppSettings CreateDefault()
    {
        var s = new AppSettings();
        foreach (var device in s.Devices)
            s.DefaultSubscriptions[device] = [$"{s.Namespace}{device}/sht30/#"];
        return s;
    }

    public IReadOnlyList<string> DefaultsFor(string device)
        => DefaultSubscriptions.TryGetValue(device, out var list) ? list : [];

    /// <summary>True when switching to <paramref name="other"/> does not require a reconnect.</summary>
    public bool SameConnectionAs(AppSettings other)
        => Host == other.Host
        && Port == other.Port
        && Username == other.Username
        && Password == other.Password
        && DiscoveryFilter == other.DiscoveryFilter;

    public AppSettings Clone() => new()
    {
        Host = Host,
        Port = Port,
        Username = Username,
        Password = Password,
        ConnectOnStartup = ConnectOnStartup,
        Namespace = Namespace,
        ControllerId = ControllerId,
        DiscoveryFilter = DiscoveryFilter,
        Devices = [.. Devices],
        DefaultSubscriptions = DefaultSubscriptions.ToDictionary(p => p.Key, p => p.Value.ToList(), StringComparer.Ordinal),
    };

    /// <summary>One "device filter" pair per line.</summary>
    public string FormatDefaults(string newline)
        => string.Join(newline, Devices.SelectMany(d => DefaultsFor(d).Select(f => $"{d} {f}")));

    /// <summary>Parses "device filter" lines. Blank lines and lines starting with "// " are ignored.
    /// Returns an error message or null.</summary>
    public static string? TryParseDefaults(
        string text,
        IReadOnlyCollection<string> devices,
        string ns,
        out Dictionary<string, List<string>> result)
    {
        result = new Dictionary<string, List<string>>(StringComparer.Ordinal);
        var lines = text.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries);
        for (var i = 0; i < lines.Length; i++)
        {
            var line = lines[i].Trim();
            if (line.Length == 0 || line.StartsWith("// ", StringComparison.Ordinal))
                continue;

            var parts = line.Split([' ', '\t'], 2, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length != 2)
                return $"Default subscriptions, line \"{line}\": expected \"<device> <filter>\".";

            var device = parts[0];
            var filter = parts[1].Trim();
            if (!devices.Contains(device))
                return $"Default subscriptions: \"{device}\" is not in the device list.";

            var error = TopicRules.ValidateDeviceFilter(filter, ns);
            if (error is not null)
                return $"Default subscriptions, \"{filter}\": {error}";

            if (!result.TryGetValue(device, out var list))
                result[device] = list = [];
            if (list.Contains(filter))
                continue;
            if (list.Count >= TopicRules.MaxFiltersPerDevice)
                return $"Default subscriptions: {device} has more than {TopicRules.MaxFiltersPerDevice} filters.";
            list.Add(filter);
        }
        return null;
    }
}

internal static class SettingsStore
{
    private const string VaultResource = "ControlPanel.MqttBroker";
    private const string TrackedPrefix = "Tracked.";

    private static IDictionary<string, object> Values => ApplicationData.Current.LocalSettings.Values;

    public static AppSettings Load()
    {
        var s = AppSettings.CreateDefault();
        if (!Values.ContainsKey(nameof(AppSettings.Host)))
            return s; // first run: defaults, no password yet

        s.Host = GetString(nameof(AppSettings.Host)) ?? s.Host;
        s.Port = Values.TryGetValue(nameof(AppSettings.Port), out var port) && port is int p ? p : s.Port;
        s.Username = GetString(nameof(AppSettings.Username)) ?? s.Username;
        s.ConnectOnStartup = Values.TryGetValue(nameof(AppSettings.ConnectOnStartup), out var cos) && cos is bool b && b;
        s.Namespace = TopicRules.NormalizeNamespace(GetString(nameof(AppSettings.Namespace)) ?? s.Namespace);
        s.ControllerId = GetString(nameof(AppSettings.ControllerId)) ?? s.ControllerId;
        s.DiscoveryFilter = GetString(nameof(AppSettings.DiscoveryFilter)) ?? s.DiscoveryFilter;

        var devices = GetString(nameof(AppSettings.Devices));
        if (devices is not null)
            s.Devices = SplitLines(devices).Where(TopicRules.IsValidId).Distinct(StringComparer.Ordinal).ToList();

        var defaults = GetString(nameof(AppSettings.DefaultSubscriptions));
        if (defaults is not null)
        {
            // Stored values were validated when saved; fall back to none if they no longer parse.
            var error = AppSettings.TryParseDefaults(defaults, s.Devices, s.Namespace, out var parsed);
            s.DefaultSubscriptions = error is null ? parsed : new(StringComparer.Ordinal);
        }

        s.Password = LoadPassword(s.Username);
        return s;
    }

    public static void Save(AppSettings s)
    {
        Values[nameof(AppSettings.Host)] = s.Host;
        Values[nameof(AppSettings.Port)] = s.Port;
        Values[nameof(AppSettings.Username)] = s.Username;
        Values[nameof(AppSettings.ConnectOnStartup)] = s.ConnectOnStartup;
        Values[nameof(AppSettings.Namespace)] = s.Namespace;
        Values[nameof(AppSettings.ControllerId)] = s.ControllerId;
        Values[nameof(AppSettings.DiscoveryFilter)] = s.DiscoveryFilter;
        Values[nameof(AppSettings.Devices)] = string.Join("\n", s.Devices);
        Values[nameof(AppSettings.DefaultSubscriptions)] = s.FormatDefaults("\n");
        SavePassword(s.Username, s.Password);
    }

    public static List<string> LoadTracked(string device)
        => GetString(TrackedPrefix + device) is { } text ? SplitLines(text).ToList() : [];

    public static void SaveTracked(string device, IEnumerable<string> filters)
        => Values[TrackedPrefix + device] = string.Join("\n", filters);

    private static string? GetString(string key)
        => Values.TryGetValue(key, out var value) ? value as string : null;

    private static IEnumerable<string> SplitLines(string text)
        => text.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries).Select(l => l.Trim()).Where(l => l.Length > 0);

    private static string LoadPassword(string username)
    {
        try
        {
            var credential = new PasswordVault().Retrieve(VaultResource, username);
            credential.RetrievePassword();
            return credential.Password;
        }
        catch (Exception)
        {
            return string.Empty; // nothing stored for this user (Retrieve throws when not found)
        }
    }

    private static void SavePassword(string username, string password)
    {
        var vault = new PasswordVault();
        try
        {
            foreach (var old in vault.FindAllByResource(VaultResource))
                vault.Remove(old);
        }
        catch (Exception)
        {
            // FindAllByResource throws when the resource has no credentials yet.
        }

        if (password.Length > 0)
            vault.Add(new PasswordCredential(VaultResource, username, password));
    }

    // Kept for symmetry with Port parsing in the settings dialog.
    internal static bool TryParsePort(string text, out int port)
        => int.TryParse(text.Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out port) && port is > 0 and <= 65535;
}
