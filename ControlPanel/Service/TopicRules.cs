using System;
using System.Text;

namespace ControlPanel.Service;

internal static class TopicRules
{
    /// <summary>Firmware limit on a filter payload, in UTF-8 bytes.</summary>
    public const int MaxFilterBytes = 192;

    /// <summary>Firmware limit on data filters per device.</summary>
    public const int MaxFiltersPerDevice = 8;

    public const string SubscribeAction = "subscribe";
    public const string UnsubscribeAction = "unsubscribe";

    private static readonly UTF8Encoding StrictUtf8 = new(encoderShouldEmitUTF8Identifier: false, throwOnInvalidBytes: true);

    /// <summary>"SENG3030/Wednesday" or "/SENG3030/Wednesday/" -> "SENG3030/Wednesday/".</summary>
    public static string NormalizeNamespace(string ns)
    {
        ns = ns.Trim().Trim('/');
        return ns.Length == 0 ? string.Empty : ns + "/";
    }

    /// <summary>{namespace}{controller}/{display device}/{subscribe|unsubscribe}</summary>
    public static string ControlTopic(string ns, string controllerId, string deviceId, string action)
        => $"{ns}{controllerId}/{deviceId}/{action}";

    public static bool IsControlTopic(string topic)
        => topic.EndsWith("/" + SubscribeAction, StringComparison.Ordinal)
        || topic.EndsWith("/" + UnsubscribeAction, StringComparison.Ordinal);

    /// <summary>An ID becomes a single topic level, so it must not contain '/', '+' or '#'.</summary>
    public static bool IsValidId(string id)
        => id.Length > 0
        && id.IndexOfAny(['/', '+', '#', ' ', '\t', '\0']) < 0;

    /// <summary>Generic MQTT filter syntax: non-empty, valid UTF-8 size, wildcards occupy a whole
    /// level and '#' only appears last. Returns an error message or null.</summary>
    public static string? CheckFilterSyntax(string filter)
    {
        if (string.IsNullOrEmpty(filter))
            return "Filter is empty.";
        if (filter.Trim().Length != filter.Length)
            return "Filter has leading or trailing spaces.";
        if (filter.Contains('\0'))
            return "Filter contains a NUL character.";

        var levels = filter.Split('/');
        for (var i = 0; i < levels.Length; i++)
        {
            var level = levels[i];
            if (level.Contains('#') && (level != "#" || i != levels.Length - 1))
                return "'#' must be a whole level and the last one.";
            if (level.Contains('+') && level != "+")
                return "'+' must be a whole level.";
        }
        return null;
    }

    /// <summary>Everything a filter must satisfy before it is sent to a display device.
    /// Returns an error message or null.</summary>
    public static string? ValidateDeviceFilter(string filter, string ns)
    {
        var error = CheckFilterSyntax(filter);
        if (error is not null)
            return error;

        var bytes = Encoding.UTF8.GetByteCount(filter);
        if (bytes > MaxFilterBytes)
            return $"Filter is {bytes} bytes; the device accepts at most {MaxFilterBytes}.";

        if (!filter.StartsWith(ns, StringComparison.Ordinal))
            return $"Filter must start with the namespace '{ns}'.";

        // The level right after the namespace is the data source. Subscribing a device to
        // the whole namespace ('#') would flood it with the entire class's traffic.
        var sourceLevel = filter.Substring(ns.Length).Split('/')[0];
        if (sourceLevel.Length == 0 || sourceLevel == "#")
            return "Choose a data source (or '+') below the namespace; the whole namespace would flood the device.";

        return null;
    }

    /// <summary>Short, display-safe rendering of a payload.</summary>
    public static string Preview(string topic, byte[] payload)
    {
        if (payload.Length == 0)
            return "(empty)";
        if (topic.EndsWith("/mic/bytes", StringComparison.Ordinal) || !TryDecodeText(payload, out var text))
            return $"<binary, {payload.Length} bytes>";
        return text.Length > 160 ? text[..160] + "…" : text;
    }

    private static bool TryDecodeText(byte[] payload, out string text)
    {
        text = string.Empty;
        try
        {
            text = StrictUtf8.GetString(payload);
        }
        catch (DecoderFallbackException)
        {
            return false;
        }

        foreach (var c in text)
            if (char.IsControl(c) && c is not ('\r' or '\n' or '\t'))
                return false;
        return true;
    }
}
