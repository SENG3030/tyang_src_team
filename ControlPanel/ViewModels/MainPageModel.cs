using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using ControlPanel.Service;
using MQTTnet;
using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using Windows.UI.Xaml.Controls;

namespace ControlPanel.ViewModels
{
    public partial class MainPageModel : ObservableObject
    {
        private const string Host = "p07da41d.ala.us-east-1.emqxsl.com";
        private const int Port = 8883;
        private const string Username = "tyang2896";
        private const string Password = "2896";
        private static readonly string ClientId = $"control-panel-{Guid.NewGuid().ToString("N").Substring(0, 8)}";
        private readonly MqttService _mqtt;

        private const string topic = "SENG3030/Wednesday/tyang2896/tyang2896/subscribe";
        private const string payload = "SENG3030/Wednesday/zdong3119/sht30/#";

        public List<string> Devices { get; } = ["zdong3119", "delibe0152"];

        [ObservableProperty]
        public partial string? SelectedDevice { get; set; }

        public TreeViewNode? SelectedNode { get; set; }

        public MainPageModel()
        {
            _mqtt = new MqttService(new MqttSettings(Host, Port, Username, Password, ClientId));
        }

        [RelayCommand]
        private async Task ConnectAsync()
        {
            var success = await _mqtt.ConnectAsync();
            if (success)
            {
                Debug.WriteLine("Yes");
            }
            else
            {
                Debug.WriteLine("No");
            }
        }

        [RelayCommand]
        private async Task SubscribeAsync()
        {
            if (SelectedDevice is null || SelectedNode is null)
                return;

            var filter = GetFilter(SelectedNode);
            await _mqtt.SendSubscribeAsync(SelectedDevice, filter);
        }

        private static string GetFilter(TreeViewNode node) => node.Parent.Depth == -1 ? $"{node.Content}" : $"{GetFilter(node.Parent)}/{node.Content}";
    }
}
