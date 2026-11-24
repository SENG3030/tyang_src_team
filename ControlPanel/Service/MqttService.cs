using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using MQTTnet;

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
                .WithCertificateValidationHandler(_ => true))
            .Build();
    }

    private const string CaResourceName = "mqtt-ca.crt";

    private static X509Certificate2 LoadEmbeddedCa()
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(CaResourceName);
        using var reader = new StreamReader(stream!);
        return X509Certificate2.CreateFromPem(reader.ReadToEnd());
    }


    internal async Task<bool> ConnectAsync(CancellationToken ct = default)
    {
        var result = await _client.ConnectAsync(_options, ct);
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
        else {
            return false;
        }
    }
}

