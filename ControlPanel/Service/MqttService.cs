using MQTTnet;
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

internal class MqttService
{
    private readonly IMqttClient _client;
    private readonly MqttClientOptions _options;
    private readonly X509Certificate2 _caCert;

    internal MqttService(MqttSettings settings)
    {
        _caCert = LoadEmbeddedCa();
        _client = new MqttClientFactory().CreateMqttClient();
        _options = new MqttClientOptionsBuilder()
            .WithTcpServer(settings.Host, settings.Port)
            .WithClientId(settings.ClientId)
            .WithCredentials(settings.Username, settings.Password)
            .WithTlsOptions(o => o
                .UseTls()
                .WithCertificateValidationHandler(args =>
                {
                    const SslPolicyErrors fatal =
                        SslPolicyErrors.RemoteCertificateNotAvailable |
                        SslPolicyErrors.RemoteCertificateNameMismatch;
                    if (args.Certificate is null || (args.SslPolicyErrors & fatal) != 0)
                        return false;

                    using var chain = new X509Chain();
                    chain.ChainPolicy.TrustMode = X509ChainTrustMode.CustomRootTrust;
                    chain.ChainPolicy.CustomTrustStore.Add(_caCert);
                    chain.ChainPolicy.RevocationMode = X509RevocationMode.NoCheck;

                    if (args.Chain is not null)
                        foreach (var element in args.Chain.ChainElements)
                            chain.ChainPolicy.ExtraStore.Add(element.Certificate);

                    var serverCert = args.Certificate as X509Certificate2
                                     ?? new X509Certificate2(args.Certificate);

                    return chain.Build(serverCert);
                }))
            .Build();
    }

    private const string CaResourceName = "mqtt-ca.crt";

    private static X509Certificate2 LoadEmbeddedCa()
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(CaResourceName);
        using var reader = new StreamReader(stream!);
        return X509Certificate2.CreateFromPem(reader.ReadToEnd());
    }


    internal async Task<bool> ConnectAsync(CancellationToken cancellationToken = default)
    {
        var result = await _client.ConnectAsync(_options, cancellationToken);
        if (result != null)
        {
            if (result.ResultCode == MqttClientConnectResultCode.Success)
            {
                return true;
            }
            else
            {
                return false;
            }
        }
        else
        {
            return false;
        }
    }

    internal async Task DisconnectAsync()
    {
        await _client.DisconnectAsync();
    }

    internal async Task PublishAsync(string topic, string payload)
    {
        var applicationMessage = new MqttApplicationMessageBuilder()
            .WithTopic(topic)
            .WithPayload(payload)
            .WithRetainFlag(false)
            .WithQualityOfServiceLevel(MQTTnet.Protocol.MqttQualityOfServiceLevel.AtLeastOnce)
            .Build();

        await _client.PublishAsync(applicationMessage);
    }

    internal async Task SendSubscribeAsync(string deviceId, string filter)
        => await SendControlAsync(deviceId, "subscribe", filter);

    internal async Task SendUnsubscribeAsync(string deviceId, string filter)
        => await SendControlAsync(deviceId, "unsubscribe", filter);

    private async Task SendControlAsync(string deviceId, string action, string filter)
        => await PublishAsync(ControlTopic(deviceId, action), filter);

    private string ControlTopic(string deviceId, string action)
        => $"SENG3030/Wednesday/tyang2896/{deviceId}/{action}";
}

