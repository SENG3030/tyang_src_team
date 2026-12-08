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

            var programNode = new TreeViewNode { Content = "SENG3030" };
            var dateNode = new TreeViewNode { Content = "Wednesday" };
            var deviceNode1 = new TreeViewNode { Content = "delibe0152" };
            var deviceNode2 = new TreeViewNode { Content = "tyang2896" };
            var deviceNode3 = new TreeViewNode { Content = "zdong3119" };

            FilterTree.RootNodes.Add(programNode);
            
            programNode.Children.Add(dateNode);

            dateNode.Children.Add(deviceNode1);
            deviceNode1.Children.Add(new() { Content = "qmp" });
            deviceNode1.Children.Add(new() { Content = "sht30" });
            deviceNode1.Children.Add(new() { Content = "imu" });
            deviceNode1.Children.Add(new() { Content = "mic" });

            dateNode.Children.Add(deviceNode2);
            deviceNode2.Children.Add(new() { Content = "qmp" });
            deviceNode2.Children.Add(new() { Content = "sht30" });
            deviceNode2.Children.Add(new() { Content = "imu" });
            deviceNode2.Children.Add(new() { Content = "mic" });

            dateNode.Children.Add(deviceNode3);
            deviceNode3.Children.Add(new() { Content = "qmp" });
            deviceNode3.Children.Add(new() { Content = "sht30" });
            deviceNode3.Children.Add(new() { Content = "imu" });
            deviceNode3.Children.Add(new() { Content = "mic" });
        }

        private void FilterTree_ItemInvoked(TreeView sender, TreeViewItemInvokedEventArgs args)
        {
            if (args.InvokedItem is TreeViewNode node)
            {
                ViewModel.SelectedNode = node;
            }
        }
    }
}
