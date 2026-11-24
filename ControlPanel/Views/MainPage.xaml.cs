using ControlPanel.Service;
using System.Threading.Tasks;
using Windows.UI.Xaml.Controls;

namespace ControlPanel.Views
{
    /// <summary>
    /// An empty page that can be used on its own or navigated to within a <see cref="Frame">.
    /// </summary>
    public sealed partial class MainPage : Page
    {
        public MainPage()
        {
            InitializeComponent();
        }

        private async void Button_Loaded(object sender, Windows.UI.Xaml.RoutedEventArgs e)
        {
            var mqtt = new MqttService(new MqttSettings("p07da41d.ala.us-east-1.emqxsl.com", 8883, "tyang2896", "2896", "test-tianyang"));
            var success = await mqtt.ConnectAsync();
            if (success)
            {
                (sender as Button).Content = "Yes";
            }
            else
            {
                (sender as Button).Content = "No";
            }
        }
    }
}
