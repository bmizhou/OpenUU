using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Shapes;
using System.Windows.Shell;

namespace OpenUU.Views;

using OpenUU.Shared;

public sealed class SoftwareUpdateDialog : Window
{
    private readonly AppUpdater _updater;
    private readonly TextBlock _headingText;
    private readonly TextBlock _metaText;
    private readonly TextBlock _subLabel;
    private readonly System.Windows.Controls.Button _cancelDlBtn;
    private readonly System.Windows.Controls.RichTextBox _notesViewer;
    private string _lastRenderedMarkdown = "\0";
    private readonly Border _progressCard;
    private readonly TextBlock _progressLabel;
    private readonly System.Windows.Controls.ProgressBar _progressBar;
    private readonly Border _errorCard;
    private readonly TextBlock _errorLabel;
    private readonly Border _customBuildCard;
    private readonly TextBlock _customBuildLabel;
    private readonly System.Windows.Controls.Button _skipBtn;
    private readonly System.Windows.Controls.Button _browserBtn;
    private readonly System.Windows.Controls.Button _primaryActionBtn;
    private readonly System.Windows.Controls.Button _closeBtn;
    private readonly System.Windows.Controls.Button _topCloseBtn;
    private readonly Border _mirrorCard;
    private readonly Ellipse _mirrorDot;
    private readonly TextBlock _mirrorHeadline;
    private readonly TextBlock _mirrorSpeedText;
    private readonly Border _mirrorBadge;
    private readonly TextBlock _mirrorBadgeText;
    private readonly UniformGrid _mirrorChips;
    private MirrorSpeedTestState? _renderedMirrorState;

    private static readonly SolidColorBrush MirrorGreen = Frozen(22, 163, 74);
    private static readonly SolidColorBrush MirrorGreenSoft = Frozen(22, 163, 74, 36);
    private static readonly SolidColorBrush MirrorAmber = Frozen(217, 119, 6);
    private static readonly SolidColorBrush MirrorRed = Frozen(220, 38, 38);
    private static readonly SolidColorBrush MirrorNeutral = Frozen(161, 161, 170);
    private static readonly SolidColorBrush MirrorPlaceholder = Frozen(9, 9, 11, 26);

    public SoftwareUpdateDialog(AppUpdater updater)
    {
        _updater = updater;
        Title = L10n.T("upd.dlg.title");
        Width = 600;
        Height = 520;
        MinWidth = 520;
        MinHeight = 430;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.NoResize;
        ShowInTaskbar = false;
        UseLayoutRounding = true;
        SnapsToDevicePixels = true;
        Background = (SolidColorBrush)System.Windows.Application.Current.FindResource("CardBg");

        WindowChrome.SetWindowChrome(this, new WindowChrome
        {
            CaptionHeight = 0,
            ResizeBorderThickness = new Thickness(0),
            GlassFrameThickness = new Thickness(1),
            CornerRadius = new CornerRadius(12),
            UseAeroCaptionButtons = false
        });

        SourceInitialized += (_, _) =>
        {
            IntPtr hwnd = new WindowInteropHelper(this).Handle;
            int roundPref = Win32Interop.DWMWCP_ROUND;
            Win32Interop.DwmSetWindowAttribute(hwnd, Win32Interop.DWMWA_WINDOW_CORNER_PREFERENCE, ref roundPref, sizeof(int));
        };

        var outerGrid = new Grid();
        outerGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        outerGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        outerGrid.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });

        // Top Draggable Header
        var topHeader = new Grid
        {
            Background = new SolidColorBrush(System.Windows.Media.Color.FromRgb(248, 250, 252))
        };
        topHeader.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        topHeader.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        topHeader.MouseLeftButtonDown += (_, e) =>
        {
            if (e.ButtonState == MouseButtonState.Pressed && !_updater.IsInstalling)
            {
                try { DragMove(); } catch { }
            }
        };

        var headerRow = new StackPanel
        {
            Orientation = System.Windows.Controls.Orientation.Horizontal,
            Margin = new Thickness(22, 15, 12, 14)
        };
        if (IconCompositor.BrandSquircleIcon != null)
        {
            headerRow.Children.Add(new System.Windows.Controls.Image
            {
                Source = IconCompositor.BrandSquircleIcon,
                Width = 40,
                Height = 40,
                Margin = new Thickness(0, 0, 12, 0)
            });
        }

        var titleCol = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        _headingText = new TextBlock
        {
            FontSize = 16,
            FontWeight = FontWeights.Bold,
            Foreground = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextPrimary")
        };
        _metaText = new TextBlock
        {
            FontSize = 11.5,
            Foreground = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextSecondary"),
            Margin = new Thickness(0, 3, 0, 0)
        };
        titleCol.Children.Add(_headingText);
        titleCol.Children.Add(_metaText);
        headerRow.Children.Add(titleCol);
        Grid.SetColumn(headerRow, 0);
        topHeader.Children.Add(headerRow);

        _topCloseBtn = new System.Windows.Controls.Button
        {
            VerticalAlignment = VerticalAlignment.Top,
            ToolTip = L10n.T("btn.close"),
            Style = (Style)System.Windows.Application.Current.FindResource("WindowCloseBtnStyle")
        };
        var closeCanvas = new Canvas { Width = 10, Height = 10 };
        var closePath = new Path
        {
            Data = Geometry.Parse("M 0.5,0.5 L 9.5,9.5 M 9.5,0.5 L 0.5,9.5"),
            StrokeThickness = 1.3
        };
        closePath.SetBinding(Shape.StrokeProperty, new System.Windows.Data.Binding("Foreground")
        {
            RelativeSource = new System.Windows.Data.RelativeSource(System.Windows.Data.RelativeSourceMode.FindAncestor, typeof(System.Windows.Controls.Button), 1)
        });
        closeCanvas.Children.Add(closePath);
        _topCloseBtn.Content = closeCanvas;
        _topCloseBtn.Click += (_, _) => { if (!_updater.IsInstalling) Close(); };
        Grid.SetColumn(_topCloseBtn, 1);
        topHeader.Children.Add(_topCloseBtn);

        Grid.SetRow(topHeader, 0);
        outerGrid.Children.Add(topHeader);

        var divider = new Border
        {
            Height = 1,
            Background = (SolidColorBrush)System.Windows.Application.Current.FindResource("DividerBrush")
        };
        Grid.SetRow(divider, 1);
        outerGrid.Children.Add(divider);

        var root = new Grid { Margin = new Thickness(22, 16, 22, 20) };
        root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        // 1. Subtitle
        _subLabel = new TextBlock
        {
            Text = L10n.T("upd.dlg.notes_title"),
            FontSize = 12,
            FontWeight = FontWeights.SemiBold,
            Foreground = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextSecondary"),
            Margin = new Thickness(0, 0, 0, 6)
        };
        Grid.SetRow(_subLabel, 0);
        root.Children.Add(_subLabel);

        // 2. Release Notes Markdown Viewer
        _notesViewer = new System.Windows.Controls.RichTextBox
        {
            IsReadOnly = true,
            IsDocumentEnabled = true,
            BorderThickness = new Thickness(0),
            Background = System.Windows.Media.Brushes.Transparent,
            Foreground = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextPrimary"),
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
            Padding = new Thickness(6, 4, 6, 4)
        };
        var notesCard = new Border
        {
            Background = (SolidColorBrush)System.Windows.Application.Current.FindResource("SubtleSurfaceBg"),
            BorderBrush = (SolidColorBrush)System.Windows.Application.Current.FindResource("CardBorder"),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(6),
            Child = _notesViewer
        };
        Grid.SetRow(notesCard, 1);
        root.Children.Add(notesCard);

        // 4. Live Progress / Error Banner
        var statusHost = new StackPanel { Margin = new Thickness(0, 10, 0, 0) };

        _progressCard = new Border
        {
            Background = new SolidColorBrush(System.Windows.Media.Color.FromRgb(239, 246, 255)),
            BorderBrush = new SolidColorBrush(System.Windows.Media.Color.FromRgb(147, 197, 253)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(10, 8, 10, 8),
            Visibility = Visibility.Collapsed
        };
        var progStack = new StackPanel();
        var progTop = new Grid();
        _progressLabel = new TextBlock
        {
            FontSize = 12,
            FontFamily = new System.Windows.Media.FontFamily("Consolas"),
            Foreground = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextPrimary"),
            VerticalAlignment = VerticalAlignment.Center
        };
        _cancelDlBtn = new System.Windows.Controls.Button
        {
            Content = L10n.T("upd.dlg.cancel_dl"),
            HorizontalAlignment = System.Windows.HorizontalAlignment.Right,
            Padding = new Thickness(8, 2, 8, 2),
            FontSize = 11,
            Style = (Style)System.Windows.Application.Current.FindResource("SecondaryButtonStyle")
        };
        _cancelDlBtn.Click += (_, _) => _updater.CancelDownload();
        progTop.Children.Add(_progressLabel);
        progTop.Children.Add(_cancelDlBtn);
        _progressBar = new System.Windows.Controls.ProgressBar
        {
            Minimum = 0,
            Maximum = 100,
            Height = 6,
            Margin = new Thickness(0, 6, 0, 0)
        };
        progStack.Children.Add(progTop);
        progStack.Children.Add(_progressBar);
        _progressCard.Child = progStack;

        _errorCard = new Border
        {
            Background = new SolidColorBrush(System.Windows.Media.Color.FromRgb(254, 242, 242)),
            BorderBrush = new SolidColorBrush(System.Windows.Media.Color.FromRgb(252, 165, 165)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(10, 8, 10, 8),
            Visibility = Visibility.Collapsed
        };
        _errorLabel = new TextBlock
        {
            FontSize = 11.5,
            Foreground = new SolidColorBrush(System.Windows.Media.Color.FromRgb(185, 28, 28)),
            TextWrapping = TextWrapping.Wrap
        };
        _errorCard.Child = _errorLabel;

        _customBuildCard = new Border
        {
            Background = new SolidColorBrush(System.Windows.Media.Color.FromRgb(255, 251, 235)),
            BorderBrush = new SolidColorBrush(System.Windows.Media.Color.FromRgb(252, 211, 77)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(10, 8, 10, 8),
            Margin = new Thickness(0, 0, 0, 8),
            Visibility = Visibility.Visible
        };
        _customBuildLabel = new TextBlock
        {
            Text = L10n.T("upd.custom_build.notice"),
            FontSize = 11.5,
            Foreground = new SolidColorBrush(System.Windows.Media.Color.FromRgb(146, 64, 14)),
            TextWrapping = TextWrapping.Wrap
        };
        _customBuildCard.Child = _customBuildLabel;

        // Mirror speed test strip: headline + latency badge, then one chip per mirror.
        _mirrorCard = new Border
        {
            Background = (SolidColorBrush)System.Windows.Application.Current.FindResource("SubtleSurfaceBg"),
            BorderBrush = (SolidColorBrush)System.Windows.Application.Current.FindResource("CardBorder"),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(10, 8, 10, 10),
            Margin = new Thickness(0, 0, 0, 8),
            Visibility = Visibility.Collapsed,
            RenderTransform = new TranslateTransform()
        };
        var mirrorStack = new StackPanel();
        var mirrorTop = new DockPanel { LastChildFill = true, Margin = new Thickness(0, 0, 0, 8) };
        _mirrorDot = new Ellipse
        {
            Width = 7,
            Height = 7,
            Fill = MirrorNeutral,
            Margin = new Thickness(1, 0, 8, 0),
            VerticalAlignment = VerticalAlignment.Center
        };
        DockPanel.SetDock(_mirrorDot, Dock.Left);
        var badgeRow = new StackPanel
        {
            Orientation = System.Windows.Controls.Orientation.Horizontal,
            VerticalAlignment = VerticalAlignment.Center
        };
        _mirrorSpeedText = new TextBlock
        {
            FontSize = 10.5,
            FontFamily = new System.Windows.Media.FontFamily("Consolas"),
            Foreground = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextSecondary"),
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0, 0, 6, 0)
        };
        _mirrorBadgeText = new TextBlock
        {
            FontSize = 10.5,
            FontWeight = FontWeights.SemiBold,
            FontFamily = new System.Windows.Media.FontFamily("Consolas"),
            Foreground = MirrorGreen
        };
        _mirrorBadge = new Border
        {
            Background = MirrorGreenSoft,
            CornerRadius = new CornerRadius(9),
            Padding = new Thickness(7, 1, 7, 1),
            Child = _mirrorBadgeText,
            RenderTransformOrigin = new System.Windows.Point(0.5, 0.5),
            RenderTransform = new ScaleTransform(1, 1)
        };
        badgeRow.Children.Add(_mirrorSpeedText);
        badgeRow.Children.Add(_mirrorBadge);
        DockPanel.SetDock(badgeRow, Dock.Right);
        _mirrorHeadline = new TextBlock
        {
            FontSize = 12,
            FontWeight = FontWeights.Medium,
            Foreground = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextPrimary"),
            TextTrimming = TextTrimming.CharacterEllipsis,
            VerticalAlignment = VerticalAlignment.Center
        };
        mirrorTop.Children.Add(_mirrorDot);
        mirrorTop.Children.Add(badgeRow);
        mirrorTop.Children.Add(_mirrorHeadline);
        _mirrorChips = new UniformGrid { Rows = 1 };
        mirrorStack.Children.Add(mirrorTop);
        mirrorStack.Children.Add(_mirrorChips);
        _mirrorCard.Child = mirrorStack;

        statusHost.Children.Add(_customBuildCard);
        statusHost.Children.Add(_mirrorCard);
        statusHost.Children.Add(_progressCard);
        statusHost.Children.Add(_errorCard);
        Grid.SetRow(statusHost, 2);
        root.Children.Add(statusHost);

        // 4. Action Buttons
        var footer = new Grid { Margin = new Thickness(0, 14, 0, 0) };
        var leftBtns = new StackPanel { Orientation = System.Windows.Controls.Orientation.Horizontal };
        _skipBtn = new System.Windows.Controls.Button
        {
            Content = L10n.T("upd.dlg.skip"),
            Padding = new Thickness(10, 6, 10, 6),
            FontSize = 12,
            Margin = new Thickness(0, 0, 8, 0),
            Style = (Style)System.Windows.Application.Current.FindResource("SecondaryButtonStyle")
        };
        _skipBtn.Click += (_, _) =>
        {
            _updater.SkipCurrentAvailableVersion();
            Close();
        };

        var ghBtn = new System.Windows.Controls.Button
        {
            Content = "GitHub Releases",
            Padding = new Thickness(10, 6, 10, 6),
            FontSize = 12,
            Style = (Style)System.Windows.Application.Current.FindResource("SecondaryButtonStyle")
        };
        ghBtn.Click += (_, _) =>
        {
            string url = _updater.ReleaseInfo?.HtmlUrl ?? AppUpdater.GithubReleasesPage;
            try { Process.Start(new ProcessStartInfo(url) { UseShellExecute = true }); } catch { }
        };
        leftBtns.Children.Add(_skipBtn);
        leftBtns.Children.Add(ghBtn);

        var rightBtns = new StackPanel
        {
            Orientation = System.Windows.Controls.Orientation.Horizontal,
            HorizontalAlignment = System.Windows.HorizontalAlignment.Right
        };
        _closeBtn = new System.Windows.Controls.Button
        {
            Content = L10n.T("btn.later"),
            Padding = new Thickness(12, 6, 12, 6),
            FontSize = 12,
            Margin = new Thickness(0, 0, 8, 0),
            Style = (Style)System.Windows.Application.Current.FindResource("SecondaryButtonStyle")
        };
        _closeBtn.Click += (_, _) => Close();

        _browserBtn = new System.Windows.Controls.Button
        {
            Content = L10n.T("upd.dlg.browser"),
            Padding = new Thickness(12, 6, 12, 6),
            FontSize = 12,
            Margin = new Thickness(0, 0, 8, 0),
            Style = (Style)System.Windows.Application.Current.FindResource("SecondaryButtonStyle")
        };
        _browserBtn.Click += (_, _) => _updater.OpenReleaseInBrowser();

        _primaryActionBtn = new System.Windows.Controls.Button
        {
            Content = L10n.T("upd.dlg.one_click"),
            Padding = new Thickness(14, 6, 14, 6),
            FontSize = 12.5,
            Style = (Style)System.Windows.Application.Current.FindResource("PrimaryButtonStyle")
        };
        _primaryActionBtn.Click += async (_, _) =>
        {
            await _updater.CheckForUpdatesAsync(manual: true);
        };

        rightBtns.Children.Add(_closeBtn);
        rightBtns.Children.Add(_browserBtn);
        rightBtns.Children.Add(_primaryActionBtn);

        footer.Children.Add(leftBtns);
        footer.Children.Add(rightBtns);
        Grid.SetRow(footer, 3);
        root.Children.Add(footer);

        Grid.SetRow(root, 2);
        outerGrid.Children.Add(root);

        Content = new Border
        {
            BorderBrush = (SolidColorBrush)System.Windows.Application.Current.FindResource("ControlBorder"),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(12),
            Background = (SolidColorBrush)System.Windows.Application.Current.FindResource("CardBg"),
            ClipToBounds = true,
            Child = outerGrid
        };

        _updater.PropertyChanged += OnUpdaterPropertyChanged;
        L10n.LanguageChanged += OnLanguageChanged;
        Closed += (_, _) =>
        {
            _updater.PropertyChanged -= OnUpdaterPropertyChanged;
            L10n.LanguageChanged -= OnLanguageChanged;
        };
        SyncUi();
    }

    private void OnLanguageChanged()
    {
        Dispatcher.BeginInvoke(() =>
        {
            Title = L10n.T("upd.dlg.title");
            _topCloseBtn.ToolTip = L10n.T("btn.close");
            _subLabel.Text = L10n.T("upd.dlg.notes_title");
            _customBuildLabel.Text = L10n.T("upd.custom_build.notice");
            _cancelDlBtn.Content = L10n.T("upd.dlg.cancel_dl");
            _skipBtn.Content = L10n.T("upd.dlg.skip");
            _browserBtn.Content = L10n.T("upd.dlg.view_upstream");
            _renderedMirrorState = null;
            SyncUi();
        });
    }

    private void OnUpdaterPropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        Dispatcher.BeginInvoke(SyncUi);
    }

    private void SyncUi()
    {
        var info = _updater.ReleaseInfo;
        bool hasUpdate = info?.HasUpdate == true;

        _headingText.Text = hasUpdate
            ? L10n.F("upd.dlg.found_heading", info!.TagName)
            : L10n.F("upd.status.latest", AppVersion.Display);

        var curVerLabel = AppVersion.IsBeta ? $"{AppVersion.Display} [BETA]" : AppVersion.Display;
        var metaParts = new List<string> { L10n.F("upd.dlg.meta_ver", curVerLabel) };
        if (info != null)
        {
            if (info.IsPrerelease)
                metaParts.Add($"[{L10n.T("upd.sheet.beta_badge")}]");
            if (!string.IsNullOrEmpty(info.FormattedDate))
                metaParts.Add(L10n.F("upd.dlg.meta_date", info.FormattedDate));
            if (!string.IsNullOrEmpty(info.FormattedSize))
                metaParts.Add(L10n.F("upd.dlg.meta_size", info.FormattedSize));
        }
        _metaText.Text = string.Join("  ·  ", metaParts);

        string rawMd = !string.IsNullOrWhiteSpace(info?.ReleaseNotes)
            ? info!.ReleaseNotes
            : L10n.T("upd.dlg.no_notes");
        if (!string.Equals(rawMd, _lastRenderedMarkdown, StringComparison.Ordinal))
        {
            _lastRenderedMarkdown = rawMd;
            _notesViewer.Document = BuildMarkdownDocument(rawMd);
        }

        _customBuildCard.Visibility = Visibility.Visible;
        _customBuildLabel.Text = L10n.T("upd.custom_build.notice");

        _progressCard.Visibility = Visibility.Collapsed;
        _progressLabel.Text = _updater.InstallStatusText;
        _progressBar.Value = _updater.DownloadProgressPct;
        SyncMirrorStrip();

        bool hasErr = !string.IsNullOrEmpty(_updater.InstallErrorText) &&
                      !string.Equals(_updater.InstallErrorText, L10n.T("upd.custom_build.notice"), StringComparison.Ordinal);
        _errorCard.Visibility = hasErr ? Visibility.Visible : Visibility.Collapsed;
        _errorLabel.Text = _updater.InstallErrorText;

        _skipBtn.Visibility = hasUpdate ? Visibility.Visible : Visibility.Collapsed;
        // Hide direct download button in custom WGC build; users can open GitHub Releases from the left button.
        _browserBtn.Visibility = Visibility.Collapsed;
        _closeBtn.Content = hasUpdate ? L10n.T("btn.later") : L10n.T("btn.close");

        bool busy = _updater.IsChecking;
        _skipBtn.IsEnabled = !busy;
        _browserBtn.IsEnabled = false;
        _closeBtn.IsEnabled = true;
        _topCloseBtn.IsEnabled = true;
        _primaryActionBtn.IsEnabled = !busy;
        _primaryActionBtn.Content = _updater.IsChecking
            ? L10n.T("upd.btn.checking")
            : L10n.T("upd.dlg.recheck");
    }

    private static SolidColorBrush Frozen(byte r, byte g, byte b, byte a = 255)
    {
        var brush = new SolidColorBrush(System.Windows.Media.Color.FromArgb(a, r, g, b));
        brush.Freeze();
        return brush;
    }

    private static bool MotionEnabled => SystemParameters.ClientAreaAnimation;

    private void SyncMirrorStrip()
    {
        var state = _updater.MirrorTest;
        bool show = _updater.IsInstalling && state.Phase != MirrorTestPhase.Idle;
        bool wasVisible = _mirrorCard.Visibility == Visibility.Visible;
        _mirrorCard.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        if (!show)
        {
            _renderedMirrorState = null;
            _mirrorDot.BeginAnimation(OpacityProperty, null);
            return;
        }
        if (!wasVisible && MotionEnabled)
        {
            var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
            _mirrorCard.BeginAnimation(OpacityProperty, new DoubleAnimation(0, 1, TimeSpan.FromMilliseconds(220)) { EasingFunction = ease });
            ((TranslateTransform)_mirrorCard.RenderTransform).BeginAnimation(
                TranslateTransform.YProperty,
                new DoubleAnimation(-6, 0, TimeSpan.FromMilliseconds(260)) { EasingFunction = ease });
        }

        // Progress ticks fire PropertyChanged ~12x/s; only rebuild when the race state itself changed.
        if (ReferenceEquals(state, _renderedMirrorState)) return;
        var previous = _renderedMirrorState;
        _renderedMirrorState = state;

        var active = state.Active;
        string name = active?.Label ?? "";
        _mirrorHeadline.Text = state.Phase switch
        {
            MirrorTestPhase.Selected => L10n.F("upd.mirror.selected", name),
            MirrorTestPhase.Untested => L10n.F("upd.mirror.untested", name),
            MirrorTestPhase.Fallback => L10n.F("upd.mirror.fallback", name),
            _ => L10n.T("upd.mirror.testing")
        };

        _mirrorDot.Fill = state.Phase switch
        {
            MirrorTestPhase.Selected => MirrorGreen,
            MirrorTestPhase.Untested or MirrorTestPhase.Fallback => MirrorAmber,
            _ => MirrorNeutral
        };
        if (state.Phase == MirrorTestPhase.Testing && MotionEnabled)
        {
            if (previous?.Phase != MirrorTestPhase.Testing)
            {
                _mirrorDot.BeginAnimation(OpacityProperty, new DoubleAnimation(1, 0.3, TimeSpan.FromMilliseconds(650))
                {
                    AutoReverse = true,
                    RepeatBehavior = RepeatBehavior.Forever,
                    EasingFunction = new SineEase { EasingMode = EasingMode.EaseInOut }
                });
            }
        }
        else
        {
            _mirrorDot.BeginAnimation(OpacityProperty, null);
        }

        bool hasMeasure = active != null && active.Status == MirrorProbeStatus.Measured;
        _mirrorBadge.Visibility = hasMeasure ? Visibility.Visible : Visibility.Collapsed;
        _mirrorSpeedText.Visibility = _mirrorBadge.Visibility;
        if (hasMeasure)
        {
            _mirrorBadgeText.Text = L10n.F("upd.mirror.ms", active!.Ms);
            _mirrorSpeedText.Text = $"{active.Mbps:F1} MB/s";
            if (previous?.Active?.Status != MirrorProbeStatus.Measured && MotionEnabled)
            {
                var pop = new DoubleAnimation(0.8, 1, TimeSpan.FromMilliseconds(320))
                {
                    EasingFunction = new BackEase { EasingMode = EasingMode.EaseOut, Amplitude = 0.5 }
                };
                var scale = (ScaleTransform)_mirrorBadge.RenderTransform;
                scale.BeginAnimation(ScaleTransform.ScaleXProperty, pop);
                scale.BeginAnimation(ScaleTransform.ScaleYProperty, pop);
            }
        }

        _mirrorChips.Children.Clear();
        _mirrorChips.Columns = Math.Max(1, state.Probes.Count);
        for (int i = 0; i < state.Probes.Count; i++)
        {
            var probe = state.Probes[i];
            var prevProbe = previous?.Probes.FirstOrDefault(p => p.Id == probe.Id);
            var chip = BuildMirrorChip(probe, probe.Id == state.ActiveId, state.Phase, isLast: i == state.Probes.Count - 1);
            _mirrorChips.Children.Add(chip);
            if (MotionEnabled && prevProbe != null && prevProbe.Status != probe.Status)
            {
                chip.BeginAnimation(OpacityProperty, new DoubleAnimation(0.35, chip.Opacity, TimeSpan.FromMilliseconds(240)));
            }
        }
    }

    private Border BuildMirrorChip(MirrorProbeState probe, bool isActive, MirrorTestPhase phase, bool isLast)
    {
        var textPrimary = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextPrimary");
        var textSecondary = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextSecondary");
        bool degraded = phase is MirrorTestPhase.Fallback or MirrorTestPhase.Untested;
        bool isFastest = isActive && phase == MirrorTestPhase.Selected;

        var dot = new Ellipse { Width = 7, Height = 7, Margin = new Thickness(0, 4, 7, 0), VerticalAlignment = VerticalAlignment.Top };
        switch (probe.Status)
        {
            case MirrorProbeStatus.Measured:
                dot.Fill = isActive ? (degraded ? MirrorAmber : MirrorGreen) : MirrorNeutral;
                break;
            case MirrorProbeStatus.Unreachable:
                dot.Fill = MirrorRed;
                break;
            case MirrorProbeStatus.Outpaced:
                dot.Fill = isActive && degraded ? MirrorAmber : System.Windows.Media.Brushes.Transparent;
                dot.Stroke = isActive && degraded ? MirrorAmber : MirrorNeutral;
                dot.StrokeThickness = 1.2;
                break;
            default:
                dot.Fill = isActive && degraded ? MirrorAmber : MirrorNeutral;
                if (MotionEnabled)
                {
                    dot.BeginAnimation(OpacityProperty, new DoubleAnimation(1, 0.3, TimeSpan.FromMilliseconds(650))
                    {
                        AutoReverse = true,
                        RepeatBehavior = RepeatBehavior.Forever
                    });
                }
                break;
        }

        var labelRow = new StackPanel { Orientation = System.Windows.Controls.Orientation.Horizontal };
        labelRow.Children.Add(new TextBlock
        {
            Text = probe.Label,
            FontSize = 11.5,
            FontWeight = isActive ? FontWeights.SemiBold : FontWeights.Normal,
            Foreground = textPrimary,
            TextTrimming = TextTrimming.CharacterEllipsis
        });
        if (isFastest)
        {
            labelRow.Children.Add(new Border
            {
                Background = MirrorGreen,
                CornerRadius = new CornerRadius(7),
                Padding = new Thickness(5, 0, 5, 1),
                Margin = new Thickness(6, 0, 0, 0),
                VerticalAlignment = VerticalAlignment.Center,
                Child = new TextBlock
                {
                    Text = L10n.T("upd.mirror.fastest"),
                    FontSize = 9,
                    FontWeight = FontWeights.Bold,
                    Foreground = System.Windows.Media.Brushes.White
                }
            });
        }

        FrameworkElement value;
        if (probe.Status == MirrorProbeStatus.Testing)
        {
            var bar = new System.Windows.Shapes.Rectangle
            {
                Width = 30,
                Height = 7,
                RadiusX = 3.5,
                RadiusY = 3.5,
                Fill = MirrorPlaceholder,
                HorizontalAlignment = System.Windows.HorizontalAlignment.Left,
                Margin = new Thickness(0, 4, 0, 2)
            };
            if (MotionEnabled)
            {
                bar.BeginAnimation(OpacityProperty, new DoubleAnimation(1, 0.4, TimeSpan.FromMilliseconds(800))
                {
                    AutoReverse = true,
                    RepeatBehavior = RepeatBehavior.Forever
                });
            }
            value = bar;
        }
        else
        {
            bool measured = probe.Status == MirrorProbeStatus.Measured;
            value = new TextBlock
            {
                Text = probe.Status switch
                {
                    MirrorProbeStatus.Measured => L10n.F("upd.mirror.ms", probe.Ms),
                    MirrorProbeStatus.Outpaced => L10n.T("upd.mirror.outpaced"),
                    _ => L10n.T("upd.mirror.unreachable")
                },
                FontSize = 10.5,
                FontFamily = measured ? new System.Windows.Media.FontFamily("Consolas") : FontFamily,
                FontWeight = isFastest ? FontWeights.SemiBold : FontWeights.Normal,
                Foreground = isFastest ? MirrorGreen : textSecondary,
                Margin = new Thickness(0, 1, 0, 0)
            };
        }

        var col = new StackPanel();
        col.Children.Add(labelRow);
        col.Children.Add(value);

        var row = new DockPanel();
        DockPanel.SetDock(dot, Dock.Left);
        row.Children.Add(dot);
        row.Children.Add(col);

        var cardBorder = (SolidColorBrush)System.Windows.Application.Current.FindResource("CardBorder");
        return new Border
        {
            Background = isActive
                ? (SolidColorBrush)System.Windows.Application.Current.FindResource("CardBg")
                : System.Windows.Media.Brushes.Transparent,
            BorderBrush = isActive ? (degraded ? MirrorAmber : MirrorGreen) : cardBorder,
            BorderThickness = new Thickness(isActive ? 1.2 : 1),
            CornerRadius = new CornerRadius(7),
            Padding = new Thickness(9, 6, 9, 6),
            Margin = new Thickness(0, 0, isLast ? 0 : 6, 0),
            Opacity = probe.Status == MirrorProbeStatus.Unreachable ? 0.6 : 1,
            Child = row
        };
    }

    internal static FlowDocument BuildMarkdownDocument(string markdown)
    {
        var textPrimary = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextPrimary");
        var textSecondary = (SolidColorBrush)System.Windows.Application.Current.FindResource("TextSecondary");
        var cardBorder = (SolidColorBrush)System.Windows.Application.Current.FindResource("CardBorder");
        var dividerBrush = (SolidColorBrush)System.Windows.Application.Current.FindResource("DividerBrush");
        var codeBg = new SolidColorBrush(System.Windows.Media.Color.FromArgb(22, 15, 23, 42));
        var quoteBar = new SolidColorBrush(System.Windows.Media.Color.FromRgb(14, 165, 233));

        var doc = new FlowDocument
        {
            PagePadding = new Thickness(6, 4, 6, 4),
            FontFamily = new System.Windows.Media.FontFamily("Microsoft YaHei UI, Segoe UI"),
            FontSize = 12.5,
            Foreground = textPrimary,
            LineHeight = 20
        };

        string[] lines = markdown.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n');
        int i = 0;
        while (i < lines.Length)
        {
            string line = lines[i];
            string trimmed = line.Trim();
            if (string.IsNullOrEmpty(trimmed))
            {
                i++;
                continue;
            }

            // 1. Fenced code block
            if (trimmed.StartsWith("```", StringComparison.Ordinal))
            {
                var codeLines = new List<string>();
                i++;
                while (i < lines.Length)
                {
                    if (lines[i].Trim().StartsWith("```", StringComparison.Ordinal))
                    {
                        i++;
                        break;
                    }
                    codeLines.Add(lines[i]);
                    i++;
                }
                var codePara = new Paragraph(new Run(string.Join("\n", codeLines)))
                {
                    FontFamily = new System.Windows.Media.FontFamily("Consolas, Microsoft YaHei UI"),
                    FontSize = 11.5,
                    Background = codeBg,
                    BorderBrush = cardBorder,
                    BorderThickness = new Thickness(1),
                    Padding = new Thickness(9, 7, 9, 7),
                    Margin = new Thickness(0, 4, 0, 6)
                };
                doc.Blocks.Add(codePara);
                continue;
            }

            // 2. Horizontal rule
            if ((trimmed.StartsWith("---", StringComparison.Ordinal) ||
                 trimmed.StartsWith("***", StringComparison.Ordinal) ||
                 trimmed.StartsWith("___", StringComparison.Ordinal)) &&
                trimmed.All(c => c is '-' or '*' or '_' or ' '))
            {
                doc.Blocks.Add(new BlockUIContainer(new Border
                {
                    Height = 1,
                    Background = dividerBrush,
                    Margin = new Thickness(0, 6, 0, 6)
                }));
                i++;
                continue;
            }

            // 3. Heading
            if (trimmed.StartsWith('#'))
            {
                int hashes = 0;
                while (hashes < trimmed.Length && trimmed[hashes] == '#') hashes++;
                if (hashes <= 6 && hashes < trimmed.Length && trimmed[hashes] == ' ')
                {
                    double sz = hashes switch { 1 => 16.0, 2 => 14.5, 3 => 13.5, _ => 12.8 };
                    var hp = new Paragraph
                    {
                        FontSize = sz,
                        FontWeight = FontWeights.Bold,
                        Margin = new Thickness(0, hashes <= 2 ? 8 : 5, 0, 4)
                    };
                    AppendInlineRuns(hp.Inlines, trimmed[(hashes + 1)..].Trim(), codeBg);
                    doc.Blocks.Add(hp);
                    if (hashes <= 2)
                    {
                        doc.Blocks.Add(new BlockUIContainer(new Border
                        {
                            Height = 1,
                            Background = dividerBrush,
                            Margin = new Thickness(0, 0, 0, 5)
                        }));
                    }
                    i++;
                    continue;
                }
            }

            // 4. Table
            if (trimmed.StartsWith('|') && i + 1 < lines.Length)
            {
                string sep = lines[i + 1].Trim();
                if (sep.StartsWith('|') && sep.Contains('-') && sep.All(c => "|:- \t".Contains(c)))
                {
                    var headers = ParseTableRow(trimmed);
                    var rows = new List<string[]>();
                    i += 2;
                    while (i < lines.Length && lines[i].Trim().StartsWith('|'))
                    {
                        rows.Add(ParseTableRow(lines[i].Trim()));
                        i++;
                    }
                    if (headers.Length > 0)
                    {
                        var tbl = new Table
                        {
                            CellSpacing = 0,
                            BorderBrush = cardBorder,
                            BorderThickness = new Thickness(1),
                            Margin = new Thickness(0, 4, 0, 6)
                        };
                        for (int c = 0; c < headers.Length; c++)
                            tbl.Columns.Add(new TableColumn());

                        var rg = new TableRowGroup();
                        var hr = new TableRow { Background = codeBg };
                        foreach (string h in headers)
                        {
                            var p = new Paragraph { Margin = new Thickness(0), FontWeight = FontWeights.SemiBold, FontSize = 11.5 };
                            AppendInlineRuns(p.Inlines, h, codeBg);
                            hr.Cells.Add(new TableCell(p)
                            {
                                Padding = new Thickness(7, 5, 7, 5),
                                BorderBrush = dividerBrush,
                                BorderThickness = new Thickness(0, 0, 0, 1)
                            });
                        }
                        rg.Rows.Add(hr);

                        foreach (var row in rows)
                        {
                            var tr = new TableRow();
                            for (int c = 0; c < headers.Length; c++)
                            {
                                string cellText = c < row.Length ? row[c] : "";
                                var p = new Paragraph { Margin = new Thickness(0), FontSize = 11.5 };
                                AppendInlineRuns(p.Inlines, cellText, codeBg);
                                tr.Cells.Add(new TableCell(p)
                                {
                                    Padding = new Thickness(7, 5, 7, 5),
                                    BorderBrush = dividerBrush,
                                    BorderThickness = new Thickness(0, 0, 0, 0.5)
                                });
                            }
                            rg.Rows.Add(tr);
                        }
                        tbl.RowGroups.Add(rg);
                        doc.Blocks.Add(tbl);
                        continue;
                    }
                }
            }

            // 5. Blockquote
            if (trimmed.StartsWith('>'))
            {
                var qLines = new List<string>();
                while (i < lines.Length && lines[i].Trim().StartsWith('>'))
                {
                    string q = lines[i].Trim()[1..].Trim();
                    if (!string.IsNullOrEmpty(q)) qLines.Add(q);
                    i++;
                }
                if (qLines.Count > 0)
                {
                    var qp = new Paragraph
                    {
                        Foreground = textSecondary,
                        Background = codeBg,
                        BorderBrush = quoteBar,
                        BorderThickness = new Thickness(3, 0, 0, 0),
                        Padding = new Thickness(9, 5, 9, 5),
                        Margin = new Thickness(0, 4, 0, 6),
                        FontSize = 12
                    };
                    AppendInlineRuns(qp.Inlines, string.Join("\n", qLines), codeBg);
                    doc.Blocks.Add(qp);
                }
                continue;
            }

            // 6. List item
            if (TryParseListLine(line, out int level, out string marker, out string itemBody))
            {
                var lp = new Paragraph
                {
                    Margin = new Thickness(14 + level * 16, 1.5, 0, 2.5),
                    TextIndent = -14
                };
                lp.Inlines.Add(new Run(marker + " ") { FontWeight = FontWeights.SemiBold, Foreground = textSecondary });
                AppendInlineRuns(lp.Inlines, itemBody, codeBg);
                doc.Blocks.Add(lp);
                i++;
                continue;
            }

            // 7. Paragraph
            var pLines = new List<string> { trimmed };
            i++;
            while (i < lines.Length)
            {
                string nl = lines[i];
                string nt = nl.Trim();
                if (string.IsNullOrEmpty(nt) || nt.StartsWith('#') || nt.StartsWith("```", StringComparison.Ordinal) ||
                    nt.StartsWith('>') || nt.StartsWith('|') || nt.StartsWith("---", StringComparison.Ordinal) ||
                    TryParseListLine(nl, out _, out _, out _))
                {
                    break;
                }
                pLines.Add(nt);
                i++;
            }
            var para = new Paragraph { Margin = new Thickness(0, 2, 0, 5) };
            AppendInlineRuns(para.Inlines, string.Join(" ", pLines), codeBg);
            doc.Blocks.Add(para);
        }

        return doc;
    }

    private static string[] ParseTableRow(string row)
    {
        string s = row.Trim();
        if (s.StartsWith('|')) s = s[1..];
        if (s.EndsWith('|')) s = s[..^1];
        return s.Split('|').Select(c => c.Trim()).ToArray();
    }

    private static bool TryParseListLine(string rawLine, out int level, out string marker, out string text)
    {
        int spaces = 0;
        foreach (char ch in rawLine)
        {
            if (ch == ' ') spaces += 1;
            else if (ch == '\t') spaces += 2;
            else break;
        }
        level = Math.Min(3, spaces / 2);
        string trimmed = rawLine.Trim();
        foreach (string p in new[] { "- ", "* ", "+ " })
        {
            if (trimmed.StartsWith(p, StringComparison.Ordinal))
            {
                marker = level == 0 ? "•" : (level == 1 ? "◦" : "▪");
                text = trimmed[p.Length..];
                return true;
            }
        }
        int d = 0;
        while (d < trimmed.Length && char.IsDigit(trimmed[d])) d++;
        if (d > 0 && trimmed[d..].StartsWith(". ", StringComparison.Ordinal))
        {
            marker = trimmed[..d] + ".";
            text = trimmed[(d + 2)..];
            return true;
        }
        marker = "";
        text = "";
        return false;
    }

    private static void AppendInlineRuns(InlineCollection inlines, string raw, System.Windows.Media.Brush codeBg)
    {
        int i = 0;
        var plain = new System.Text.StringBuilder();
        void FlushPlain()
        {
            if (plain.Length > 0)
            {
                inlines.Add(new Run(plain.ToString()));
                plain.Clear();
            }
        }

        while (i < raw.Length)
        {
            if (raw[i] == '`')
            {
                int end = raw.IndexOf('`', i + 1);
                if (end > i + 1)
                {
                    FlushPlain();
                    inlines.Add(new Run(" " + raw[(i + 1)..end] + " ")
                    {
                        FontFamily = new System.Windows.Media.FontFamily("Consolas, Microsoft YaHei UI"),
                        FontSize = 11.5,
                        Background = codeBg
                    });
                    i = end + 1;
                    continue;
                }
            }
            if (i + 1 < raw.Length && raw[i] == '*' && raw[i + 1] == '*')
            {
                int end = raw.IndexOf("**", i + 2, StringComparison.Ordinal);
                if (end > i + 2)
                {
                    FlushPlain();
                    var bold = new Bold();
                    AppendInlineRuns(bold.Inlines, raw[(i + 2)..end], codeBg);
                    inlines.Add(bold);
                    i = end + 2;
                    continue;
                }
            }
            if (raw[i] == '[')
            {
                int mid = raw.IndexOf("](", i + 1, StringComparison.Ordinal);
                int end = mid > i ? raw.IndexOf(')', mid + 2) : -1;
                if (mid > i && end > mid)
                {
                    FlushPlain();
                    string label = raw[(i + 1)..mid];
                    string url = raw[(mid + 2)..end];
                    if (Uri.TryCreate(url, UriKind.Absolute, out var uri))
                    {
                        var link = new Hyperlink(new Run(label)) { NavigateUri = uri };
                        link.RequestNavigate += (_, e) =>
                        {
                            try { Process.Start(new ProcessStartInfo(e.Uri.AbsoluteUri) { UseShellExecute = true }); } catch { }
                            e.Handled = true;
                        };
                        inlines.Add(link);
                    }
                    else
                    {
                        inlines.Add(new Run(label));
                    }
                    i = end + 1;
                    continue;
                }
            }
            if (raw[i] == '*' && (i + 1 >= raw.Length || raw[i + 1] != '*'))
            {
                int end = raw.IndexOf('*', i + 1);
                if (end > i + 1)
                {
                    FlushPlain();
                    inlines.Add(new Italic(new Run(raw[(i + 1)..end])));
                    i = end + 1;
                    continue;
                }
            }
            plain.Append(raw[i]);
            i++;
        }
        FlushPlain();
    }
}
