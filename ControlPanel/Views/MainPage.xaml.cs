using ControlPanel.ViewModels;
using System;
using Windows.UI;
using Windows.UI.Xaml;
using Windows.UI.Xaml.Controls;
using Windows.UI.Xaml.Media;

namespace ControlPanel.Views;

public sealed partial class MainPage : Page
{
    private readonly SolidColorBrush _connectedBrush = new(Color.FromArgb(255, 0x16, 0xA3, 0x4A));
    private readonly SolidColorBrush _pendingBrush = new(Color.FromArgb(255, 0xE8, 0xA3, 0x17));
    private readonly SolidColorBrush _offlineBrush = new(Color.FromArgb(255, 0x8A, 0x8A, 0x8A));
    private readonly SolidColorBrush _errorBrush = new(Color.FromArgb(255, 0xE0, 0x4F, 0x4F));
    private bool _started;

    public MainPageModel ViewModel { get; } = new();

    public MainPage()
    {
        InitializeComponent();
        ViewModel.AttachTree(FilterTree.RootNodes);
        Loaded += OnLoaded;
    }

    private async void OnLoaded(object sender, RoutedEventArgs e)
    {
        if (_started)
            return;
        _started = true;

        if (ViewModel.NeedsSetup)
            await ShowSettingsAsync();
        await ViewModel.StartAsync();
    }

    private void FilterTree_ItemInvoked(TreeView sender, TreeViewItemInvokedEventArgs args)
    {
        if (args.InvokedItem is TreeViewNode node)
            ViewModel.SelectTopicPath(TopicTree.PathOf(node));
    }

    private async void Settings_Click(object sender, RoutedEventArgs e) => await ShowSettingsAsync();

    private async System.Threading.Tasks.Task ShowSettingsAsync()
    {
        var dialog = new SettingsDialog(ViewModel.CurrentSettings);
        if (await dialog.ShowAsync() == ContentDialogResult.Primary && dialog.Result is { } settings)
            await ViewModel.ApplySettingsAsync(settings);
    }

    public Brush StateBrush(ConnectionState state) => state switch
    {
        ConnectionState.Connected => _connectedBrush,
        ConnectionState.Connecting or ConnectionState.Reconnecting => _pendingBrush,
        _ => _offlineBrush,
    };

    public Brush InfoBrush(bool hasError) => hasError ? _errorBrush : _offlineBrush;
}
