using MQTTnet;
using MQTTnet.Protocol;
using System;
using System.Buffers;
using System.IO;
using System.Net.Security;
using System.Reflection;
using System.Security.Cryptography.X509Certificates;
using System.Threading;
using System.Threading.Tasks;

namespace ControlPanel.Service;

internal sealed record MqttSettings(
    string Host,
    int Port,
    string Username,
    string Password,
    string ClientId);

internal sealed class MqttService
{
    private const string CaResourceName = "mqtt-ca.crt";

    private readonly IMqttClient _client;
    private readonly X509Certificate2 _caCert;

    /// <summary>Raised for every message received (worker thread). Args: topic, payload.</summary>
    public event Action<string, byte[]>? MessageReceived;

    /// <summary>Raised when the connection drops or a connect attempt fails (worker thread).
    /// Args: whether the client had been connected, human-readable reason.</summary>
    public event Action<bool, string>? Disconnected;

    public bool IsConnected => _client.IsConnected;

    public MqttService()
    {
        _caCert = LoadEmbeddedCa();
        _client = new MqttClientFactory().CreateMqttClient();
        _client.ApplicationMessageReceivedAsync += OnMessageReceivedAsync;
        _client.DisconnectedAsync += OnDisconnectedAsync;
    }

    public async Task ConnectAsync(MqttSettings settings, CancellationToken cancellationToken)
    {
        var options = new MqttClientOptionsBuilder()
            .WithTcpServer(settings.Host, settings.Port)
            .WithClientId(settings.ClientId)
            .WithCredentials(settings.Username, settings.Password)
            .WithCleanSession()
            .WithTimeout(TimeSpan.FromSeconds(10))
            .WithKeepAlivePeriod(TimeSpan.FromSeconds(30))
            .WithTlsOptions(o => o
                .UseTls()
                .WithCertificateValidationHandler(args => ValidateServerCertificate(args.Certificate, args.Chain, args.SslPolicyErrors)))
            .Build();

        var result = await _client.ConnectAsync(options, cancellationToken);
        if (result is null || result.ResultCode != MqttClientConnectResultCode.Success)
            throw new InvalidOperationException($"Broker refused the connection ({result?.ResultCode.ToString() ?? "no result"}).");
    }

    public async Task DisconnectAsync()
    {
        if (_client.IsConnected)
            await _client.DisconnectAsync();
    }

    public async Task SubscribeAsync(string filter, CancellationToken cancellationToken = default)
        => await _client.SubscribeAsync(filter, MqttQualityOfServiceLevel.AtMostOnce, cancellationToken);

    /// <summary>Publishes a control message. Never retained: a retained command would be
    /// replayed to the device on every reconnect.</summary>
    public async Task PublishAsync(string topic, string payload)
    {
        var message = new MqttApplicationMessageBuilder()
            .WithTopic(topic)
            .WithPayload(payload)
            .WithRetainFlag(false)
            .WithQualityOfServiceLevel(MqttQualityOfServiceLevel.AtLeastOnce)
            .Build();

        var result = await _client.PublishAsync(message);
        if (!result.IsSuccess)
            throw new InvalidOperationException($"Broker rejected the publish ({result.ReasonCode}).");
    }

    private Task OnMessageReceivedAsync(MqttApplicationMessageReceivedEventArgs e)
    {
        var message = e.ApplicationMessage;
        MessageReceived?.Invoke(message.Topic, message.Payload.ToArray());
        return Task.CompletedTask;
    }

    private Task OnDisconnectedAsync(MqttClientDisconnectedEventArgs e)
    {
        var reason = e.Exception?.Message;
        if (string.IsNullOrWhiteSpace(reason))
            reason = string.IsNullOrWhiteSpace(e.ReasonString) ? e.Reason.ToString() : e.ReasonString;
        Disconnected?.Invoke(e.ClientWasConnected, reason);
        return Task.CompletedTask;
    }

    /// <summary>Trusts only the embedded CA (DigiCert Global Root CA) and still requires the
    /// host name to match. Revocation is not checked (NoCheck).</summary>
    private bool ValidateServerCertificate(X509Certificate? certificate, X509Chain? presentedChain, SslPolicyErrors errors)
    {
        const SslPolicyErrors fatal =
            SslPolicyErrors.RemoteCertificateNotAvailable |
            SslPolicyErrors.RemoteCertificateNameMismatch;
        if (certificate is null || (errors & fatal) != 0)
            return false;

        using var chain = new X509Chain();
        chain.ChainPolicy.TrustMode = X509ChainTrustMode.CustomRootTrust;
        chain.ChainPolicy.CustomTrustStore.Add(_caCert);
        chain.ChainPolicy.RevocationMode = X509RevocationMode.NoCheck;

        if (presentedChain is not null)
            foreach (var element in presentedChain.ChainElements)
                chain.ChainPolicy.ExtraStore.Add(element.Certificate);

        var serverCert = certificate as X509Certificate2 ?? new X509Certificate2(certificate);
        return chain.Build(serverCert);
    }

    private static X509Certificate2 LoadEmbeddedCa()
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(CaResourceName)
                           ?? throw new InvalidOperationException($"Embedded resource '{CaResourceName}' is missing.");
        using var reader = new StreamReader(stream);
        return X509Certificate2.CreateFromPem(reader.ReadToEnd());
    }
}
