using ControlPanel.Service;
using System;
using System.Diagnostics;
using System.Threading.Tasks;
using Windows.UI.Xaml.Controls;
using ControlPanel.ViewModels;

namespace ControlPanel.Views
{
    /// <summary>
    /// An empty page that can be used on its own or navigated to within a <see cref="Frame">.
    /// </summary>
    public sealed partial class MainPage : Page
    {
        public MainPageModel ViewModel { get; } = new ();

        public MainPage()
        {
            InitializeComponent();
        }
    }
}
