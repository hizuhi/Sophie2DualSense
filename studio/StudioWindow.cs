using System;
using System.Collections.ObjectModel;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Data;
using System.Windows.Media;
using System.Windows.Threading;

namespace Sophie2DualSenseStudio;

public sealed class StudioWindow : Window
{
    // Theme Brushes
    private static readonly SolidColorBrush BgDeep       = BrushOf(0x0F, 0x13, 0x1D);
    private static readonly SolidColorBrush BgCard       = BrushOf(0x18, 0x1F, 0x2F);
    private static readonly SolidColorBrush BgCardAlt    = BrushOf(0x1E, 0x27, 0x3B);
    private static readonly SolidColorBrush BorderSubtle = BrushOf(0x2B, 0x37, 0x52);
    private static readonly SolidColorBrush AccentGold   = BrushOf(0xF4, 0xB8, 0x60);
    private static readonly SolidColorBrush AccentCyan   = BrushOf(0x56, 0xCC, 0xF2);
    private static readonly SolidColorBrush AccentGreen  = BrushOf(0x4A, 0xDE, 0x80);
    private static readonly SolidColorBrush AccentRed    = BrushOf(0xF8, 0x71, 0x71);
    private static readonly SolidColorBrush TextMain     = BrushOf(0xEE, 0xF2, 0xFF);
    private static readonly SolidColorBrush TextMuted    = BrushOf(0x94, 0xA3, 0xB8);

    private static SolidColorBrush BrushOf(byte r, byte g, byte b)
    {
        var br = new SolidColorBrush(Color.FromRgb(r, g, b));
        br.Freeze();
        return br;
    }

    private readonly CoreBridge _bridge;
    private readonly DispatcherTimer _timer;
    private readonly ObservableCollection<EventLogItem> _allEvents = new();
    private readonly ObservableCollection<EventLogItem> _filteredEvents = new();
    private bool _suppressUiEvents;
    private bool _needInitialConfig = true;
    private bool _wasGameConnected;
    private int _selectedSeId = -1;

    // Status Header Controls
    private Border _gameConnBadge = null!, _dsConnBadge = null!, _hdAudioBadge = null!, _lightSwatch = null!;
    private TextBlock _gameConnText = null!, _dsConnText = null!, _hdAudioText = null!;
    private TextBlock _modeText = null!, _weatherText = null!, _eventCountText = null!, _statusFooter = null!;
    private ProgressBar _meterL = null!, _meterR = null!;

    // Tab 1: Overview & Category Controls
    private CheckBox _chkEnabled = null!, _chkUsbHd = null!, _chkSuppressNative = null!;
    private CheckBox _chkSpeaker = null!, _chkStereoFoot = null!, _chkWeatherRain = null!, _chkCameraQuake = null!;
    private Slider _sldMaster = null!, _sldSpeaker = null!, _sldTrigger = null!, _sldQuake = null!, _sldNative = null!;
    private TextBlock _txtMaster = null!, _txtSpeaker = null!, _txtTrigger = null!, _txtQuake = null!, _txtNative = null!;
    private readonly CheckBox[] _catChecks = new CheckBox[9];
    private readonly Slider[] _catSliders = new Slider[9];
    private readonly TextBlock[] _catLabels = new TextBlock[9];

    // Tab 2: Adaptive Triggers & Lightbar
    private CheckBox _chkTrigEnable = null!, _chkTrigFieldZoom = null!, _chkTrigPhotoZoom = null!;
    private CheckBox _chkTrigAlchemy = null!, _chkTrigBattle = null!, _chkTrigBattleDgOnly = null!, _chkTrigCustomMinigame = null!;
    private CheckBox _chkLightEnable = null!, _chkLightDynamic = null!;
    private Slider _sldLightBright = null!, _sldLightR = null!, _sldLightG = null!, _sldLightB = null!;
    private TextBlock _txtLightBright = null!;

    // Tab 4: Live Monitor & SE Override
    private CheckBox _chkPauseLog = null!, _chkShowSuppressed = null!, _chkOvEnable = null!;
    private TextBox _txtFilter = null!;
    private DataGrid _eventGrid = null!;
    private TextBlock _txtSelectedSe = null!;
    private ComboBox _cmbOvPreset = null!;
    private Slider _sldOvGain = null!;

    private static readonly (int Id, string Label, string Desc)[] CategoryMeta =
    {
        (1, "战斗打击", "普攻 / 重击 / 暴击 / 防御格挡"),
        (2, "战斗技能与大招", "元素炸弹 / 破盾 Aura Break / 双重触发"),
        (3, "炼金调合", "放面板 / 旋转 / 连结 / 搅拌大锅 / 大成功"),
        (4, "野外采集与动作", "挥杖 / 镰刀 / 锤子 / 弹弓 / 钓鱼 / 跳跃落地"),
        (5, "全地形脚步", "草地 / 石板 / 水洼 / 雪地 / 木板 / 冰面"),
        (6, "梦境天气与环境", "晴雨雷雪切换 / 雷鸣 / 微雨滴"),
        (7, "菜单 UI 微触", "确认 / 取消 / 翻页 / 任务与配方完成"),
        (8, "剧情与过场事件", "地震 / 爆炸 / 剧情重击"),
    };

    private static readonly string[] PresetNames =
    {
        "HP_NONE",
        "HP_UI_CLICK", "HP_UI_CANCEL", "HP_UI_CONFIRM", "HP_UI_QUEST",
        "HP_FOOT_GRASS", "HP_FOOT_STONE", "HP_FOOT_WATER", "HP_FOOT_WOOD", "HP_FOOT_SNOW", "HP_FOOT_SAND", "HP_FOOT_METAL", "HP_FOOT_SLIDE",
        "HP_JUMP", "HP_LAND", "HP_SWING_LIGHT", "HP_SWING_HEAVY",
        "HP_GATHER_SOFT", "HP_GATHER_ROCK", "HP_GATHER_CRYSTAL", "HP_GATHER_WOOD", "HP_GATHER_WATER", "HP_GATHER_TREASURE",
        "HP_SLINGSHOT_PULL", "HP_SLINGSHOT_FIRE", "HP_FISHING_CAST", "HP_FISHING_BITE", "HP_FISHING_REEL",
        "HP_MIX_PUT", "HP_MIX_ROTATE", "HP_MIX_LINK", "HP_MIX_LVUP", "HP_MIX_POT_STIR", "HP_MIX_COOP", "HP_MIX_COMPLETE", "HP_MIX_GREAT_SUCCESS",
        "HP_HIT_LIGHT", "HP_HIT_MEDIUM", "HP_HIT_HEAVY", "HP_HIT_CRITICAL",
        "HP_GUARD_BLOCK", "HP_SUPPORT_GUARD",
        "HP_EXPLOSION_MED", "HP_EXPLOSION_BIG",
        "HP_MAGIC_FIRE", "HP_MAGIC_ICE", "HP_MAGIC_THUNDER", "HP_MAGIC_WIND", "HP_MAGIC_HEAL", "HP_MAGIC_BUFF", "HP_MAGIC_DEBUFF", "HP_MAGIC_CHARGE",
        "HP_AURA_DEPLOY", "HP_AURA_BREAK",
        "HP_TWIN_ACTION", "HP_DUAL_TRIGGER_CHARGE", "HP_DUAL_TRIGGER_CLIMAX", "HP_HIGH_FIVE",
        "HP_WEATHER_RAIN_SOFT", "HP_WEATHER_RAIN_HEAVY", "HP_WEATHER_THUNDER", "HP_WEATHER_SWITCH",
        "HP_EARTHQUAKE", "HP_BATTLE_START", "HP_LEVEL_UP"
    };

    private static int FindPreset(string name) => Math.Max(0, Array.IndexOf(PresetNames, name));

    public StudioWindow()
    {
        Title = "Sophie 2 DualSense Studio · 苏菲的炼金工坊2 PS5 手柄触觉调优面板";
        Width = 1080; Height = 780; MinWidth = 920; MinHeight = 640;
        Background = BgDeep;
        Foreground = TextMain;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        FontFamily = new FontFamily("Microsoft YaHei UI, Segoe UI");

        string cfgPath = Path.Combine(AppContext.BaseDirectory, "Sophie2DualSense.json");
        _bridge = new CoreBridge(cfgPath);

        Content = BuildRootLayout(cfgPath);

        _timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(50) };
        _timer.Tick += OnPollTick;
        _timer.Start();

        Closed += (_, _) =>
        {
            _timer.Stop();
            _bridge.Dispose();
        };
    }

    private UIElement BuildRootLayout(string cfgPath)
    {
        var root = new Grid { Margin = new Thickness(14) };
        root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        var header = BuildHeaderCard();
        Grid.SetRow(header, 0);
        root.Children.Add(header);

        var tabs = new TabControl { Background = Brushes.Transparent, BorderThickness = new Thickness(0) };
        tabs.Items.Add(MakeTab("总览与分类强度", BuildOverviewTab()));
        tabs.Items.Add(MakeTab("自适应扳机与灯条", BuildTriggersTab()));
        tabs.Items.Add(MakeTab("HD 触觉试震台", BuildTestPadTab()));
        tabs.Items.Add(MakeTab("实时事件监控与单事件微调", BuildEventsTab()));
        Grid.SetRow(tabs, 1);
        root.Children.Add(tabs);

        var footer = new DockPanel { Margin = new Thickness(0, 10, 0, 0) };
        var btns = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        DockPanel.SetDock(btns, Dock.Right);
        btns.Children.Add(MakeButton("恢复推荐默认值", false, OnResetDefaults));
        btns.Children.Add(MakeButton("保存配置到磁盘", true, OnSaveConfig));
        footer.Children.Add(btns);
        _statusFooter = new TextBlock { Text = $"配置文件：{cfgPath}（滑块改动毫秒级实时生效）", Foreground = TextMuted, VerticalAlignment = VerticalAlignment.Center, FontSize = 12 };
        footer.Children.Add(_statusFooter);
        Grid.SetRow(footer, 2);
        root.Children.Add(footer);

        return root;
    }

    private TabItem MakeTab(string header, UIElement content)
    {
        return new TabItem
        {
            Header = new TextBlock { Text = header, FontSize = 13, FontWeight = FontWeights.SemiBold, Padding = new Thickness(8, 3, 8, 3) },
            Content = content
        };
    }

    private Border MakeCard(UIElement child, Thickness? pad = null)
    {
        return new Border
        {
            Background = BgCard,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = pad ?? new Thickness(14),
            Margin = new Thickness(0, 0, 0, 10),
            Child = child
        };
    }

    private Border MakeBadge(string text, SolidColorBrush fg, out TextBlock tb)
    {
        tb = new TextBlock { Text = text, FontSize = 11.5, Foreground = fg };
        return new Border
        {
            Margin = new Thickness(8, 0, 0, 0),
            Padding = new Thickness(9, 3, 9, 3),
            CornerRadius = new CornerRadius(10),
            Background = BrushOf(0x2A, 0x31, 0x42),
            Child = tb
        };
    }

    private CheckBox MakeCheck(string text, bool defVal = true, bool bindCfg = true)
    {
        var cb = new CheckBox { Content = text, IsChecked = defVal, Foreground = TextMain, FontSize = 13, Margin = new Thickness(0, 4, 0, 4) };
        if (bindCfg)
        {
            cb.Checked += OnConfigControlChanged;
            cb.Unchecked += OnConfigControlChanged;
        }
        return cb;
    }

    private Button MakeButton(string text, bool gold, RoutedEventHandler onClick)
    {
        var btn = new Button
        {
            Content = text,
            Background = gold ? BrushOf(0x4A, 0x35, 0x19) : BrushOf(0x25, 0x31, 0x4B),
            Foreground = gold ? BrushOf(0xFF, 0xF4, 0xDF) : TextMain,
            BorderBrush = gold ? AccentGold : BrushOf(0x3A, 0x4B, 0x70),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(12, 6, 12, 6),
            Margin = new Thickness(4),
            FontSize = 12.5,
            FontWeight = gold ? FontWeights.SemiBold : FontWeights.Normal,
            Cursor = System.Windows.Input.Cursors.Hand
        };
        btn.Click += onClick;
        return btn;
    }

    private Grid MakeSliderRow(string label, double min, double max, double val, SolidColorBrush valBrush, out Slider sld, out TextBlock pct)
    {
        var g = new Grid { Margin = new Thickness(0, 6, 0, 6) };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(125) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(50) });
        var l = new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center, Foreground = TextMain };
        sld = new Slider { Minimum = min, Maximum = max, Value = val, VerticalAlignment = VerticalAlignment.Center, IsMoveToPointEnabled = true };
        sld.ValueChanged += OnConfigControlChanged;
        pct = new TextBlock { Text = $"{val * 100:0}%", HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center, Foreground = valBrush };
        Grid.SetColumn(sld, 1); Grid.SetColumn(pct, 2);
        g.Children.Add(l); g.Children.Add(sld); g.Children.Add(pct);
        return g;
    }

    private UIElement BuildHeaderCard()
    {
        var g = new Grid();
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

        var left = new StackPanel();
        var topRow = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        topRow.Children.Add(new TextBlock { Text = "Sophie 2 DualSense Studio", FontSize = 18, FontWeight = FontWeights.Bold, Foreground = AccentGold });
        _gameConnBadge = MakeBadge("离线预览模式（启动游戏自动联机）", TextMuted, out _gameConnText);
        _dsConnBadge   = MakeBadge("手柄未连接", AccentRed, out _dsConnText);
        _hdAudioBadge  = MakeBadge("HID 震动模式", TextMuted, out _hdAudioText);
        topRow.Children.Add(_gameConnBadge);
        topRow.Children.Add(_dsConnBadge);
        topRow.Children.Add(_hdAudioBadge);

        var subRow = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 6, 0, 0) };
        subRow.Children.Add(new TextBlock { Text = "当前场景：", Foreground = TextMuted, FontSize = 12 });
        _modeText = new TextBlock { Text = "Unknown", Foreground = AccentCyan, FontWeight = FontWeights.SemiBold, FontSize = 12, Margin = new Thickness(0, 0, 14, 0) };
        subRow.Children.Add(_modeText);
        subRow.Children.Add(new TextBlock { Text = "梦境天气：", Foreground = TextMuted, FontSize = 12 });
        _weatherText = new TextBlock { Text = "Sunny", Foreground = AccentGold, FontWeight = FontWeights.SemiBold, FontSize = 12, Margin = new Thickness(0, 0, 14, 0) };
        subRow.Children.Add(_weatherText);
        subRow.Children.Add(new TextBlock { Text = "已捕获事件：", Foreground = TextMuted, FontSize = 12 });
        _eventCountText = new TextBlock { Text = "0", Foreground = TextMain, FontWeight = FontWeights.SemiBold, FontSize = 12 };
        subRow.Children.Add(_eventCountText);

        left.Children.Add(topRow);
        left.Children.Add(subRow);
        g.Children.Add(left);

        var right = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        var meters = new StackPanel { Width = 150, Margin = new Thickness(0, 0, 14, 0) };
        var rowL = new DockPanel { Margin = new Thickness(0, 0, 0, 4) };
        rowL.Children.Add(new TextBlock { Text = "L 触觉音圈", FontSize = 11, Foreground = TextMuted, Width = 64 });
        _meterL = new ProgressBar { Height = 8, Maximum = 1, Value = 0, Foreground = AccentCyan, Background = BrushOf(0x0B, 0x0E, 0x17), BorderThickness = new Thickness(0) };
        rowL.Children.Add(_meterL);
        var rowR = new DockPanel();
        rowR.Children.Add(new TextBlock { Text = "R 触觉音圈", FontSize = 11, Foreground = TextMuted, Width = 64 });
        _meterR = new ProgressBar { Height = 8, Maximum = 1, Value = 0, Foreground = AccentGold, Background = BrushOf(0x0B, 0x0E, 0x17), BorderThickness = new Thickness(0) };
        rowR.Children.Add(_meterR);
        meters.Children.Add(rowL); meters.Children.Add(rowR);

        _lightSwatch = new Border { Width = 32, Height = 32, CornerRadius = new CornerRadius(16), BorderBrush = TextMuted, BorderThickness = new Thickness(1.5), Background = BrushOf(90, 180, 255), ToolTip = "手柄实时灯条颜色" };
        right.Children.Add(meters);
        right.Children.Add(_lightSwatch);
        Grid.SetColumn(right, 1);
        g.Children.Add(right);

        return MakeCard(g, new Thickness(14, 10, 14, 10));
    }

    private UIElement BuildOverviewTab()
    {
        var sp = new StackPanel { Margin = new Thickness(0, 8, 6, 0) };

        var topGrid = new Grid();
        topGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        topGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });

        var leftCol = new StackPanel { Margin = new Thickness(0, 0, 16, 0) };
        leftCol.Children.Add(new TextBlock { Text = "全局开关与输出管线", FontSize = 14, FontWeight = FontWeights.SemiBold, Foreground = AccentCyan, Margin = new Thickness(0, 0, 0, 8) });
        _chkEnabled        = MakeCheck("启用 PS5 DualSense 事件触觉适配");
        _chkUsbHd          = MakeCheck("USB 4 声道 HD 触觉波形合成（关闭则切回 HID 双马达震动）");
        _chkSpeaker        = MakeCheck("启用 DualSense 手柄内置扬声器微音效（炼金/破盾/宝箱/天气风铃）");
        _chkSuppressNative = MakeCheck("接管游戏原生 XInput 震动并升级为 HD 波形（防冲突叠加）");
        _chkStereoFoot     = MakeCheck("脚步声左右握把交替立体声微触");
        _chkWeatherRain    = MakeCheck("雨天 / 雷雨微雨滴环境触觉");
        _chkCameraQuake    = MakeCheck("捕获镜头震动 (CameraQuake) 低频冲击");
        leftCol.Children.Add(_chkEnabled); leftCol.Children.Add(_chkUsbHd); leftCol.Children.Add(_chkSpeaker);
        leftCol.Children.Add(_chkSuppressNative); leftCol.Children.Add(_chkStereoFoot);
        leftCol.Children.Add(_chkWeatherRain); leftCol.Children.Add(_chkCameraQuake);
        topGrid.Children.Add(leftCol);

        var rightCol = new StackPanel();
        rightCol.Children.Add(new TextBlock { Text = "总控增益", FontSize = 14, FontWeight = FontWeights.SemiBold, Foreground = AccentGold, Margin = new Thickness(0, 0, 0, 8) });
        rightCol.Children.Add(MakeSliderRow("总触觉强度", 0, 1.8, 0.85, AccentGold, out _sldMaster, out _txtMaster));
        rightCol.Children.Add(MakeSliderRow("手柄扬声器音量", 0, 1.0, 0.65, AccentGreen, out _sldSpeaker, out _txtSpeaker));
        rightCol.Children.Add(MakeSliderRow("自适应扳机力度", 0, 1.0, 0.80, AccentCyan, out _sldTrigger, out _txtTrigger));
        rightCol.Children.Add(MakeSliderRow("镜头震动增益", 0, 1.5, 0.75, TextMain, out _sldQuake, out _txtQuake));
        rightCol.Children.Add(MakeSliderRow("原生震动融合", 0, 1.5, 0.70, TextMain, out _sldNative, out _txtNative));
        Grid.SetColumn(rightCol, 1);
        topGrid.Children.Add(rightCol);
        sp.Children.Add(MakeCard(topGrid));

        var catWrap = new StackPanel();
        catWrap.Children.Add(new TextBlock { Text = "事件分类独立开关与强度（实时生效）", FontSize = 14, FontWeight = FontWeights.SemiBold, Foreground = AccentGold, Margin = new Thickness(0, 0, 0, 8) });
        var catGrid = new UniformGrid { Columns = 2 };
        foreach (var (id, label, desc) in CategoryMeta)
        {
            var card = new Border { Background = BgCardAlt, BorderBrush = BorderSubtle, BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(8), Padding = new Thickness(10), Margin = new Thickness(4) };
            var inner = new StackPanel();
            var top = new DockPanel();
            var pct = new TextBlock { Text = "100%", HorizontalAlignment = HorizontalAlignment.Right, Foreground = AccentGold, VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(pct, Dock.Right);
            var chk = MakeCheck(label, true, true);
            chk.FontWeight = FontWeights.SemiBold;
            top.Children.Add(pct); top.Children.Add(chk);
            inner.Children.Add(top);
            inner.Children.Add(new TextBlock { Text = desc, FontSize = 11.5, Foreground = TextMuted, Margin = new Thickness(0, 1, 0, 6) });
            var sld = new Slider { Minimum = 0, Maximum = 1.8, Value = 1.0, IsMoveToPointEnabled = true };
            sld.ValueChanged += OnConfigControlChanged;
            inner.Children.Add(sld);
            card.Child = inner;
            _catChecks[id] = chk; _catSliders[id] = sld; _catLabels[id] = pct;
            catGrid.Children.Add(card);
        }
        catWrap.Children.Add(catGrid);
        sp.Children.Add(MakeCard(catWrap));

        return new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Content = sp };
    }

    private UIElement BuildTriggersTab()
    {
        var sp = new StackPanel { Margin = new Thickness(0, 8, 6, 0) };

        var trigSp = new StackPanel();
        trigSp.Children.Add(new TextBlock { Text = "自适应扳机场景联动 (L2 / R2 · 严格贴合游戏原生/Steam Input 键位)", FontSize = 14, FontWeight = FontWeights.SemiBold, Foreground = AccentCyan, Margin = new Thickness(0, 0, 0, 6) });
        trigSp.Children.Add(new TextBlock { Text = "说明：奔跑为 R1、大采集小游戏为左摇杆+确认键，默认不给无绑定扳机加假阻力；所有同类操作保持左右对称。", Foreground = TextMuted, FontSize = 11.5, Margin = new Thickness(0, 0, 0, 6) });
        _chkTrigEnable = MakeCheck("启用自适应扳机总开关");
        trigSp.Children.Add(_chkTrigEnable);
        var ug = new UniformGrid { Columns = 2, Margin = new Thickness(0, 4, 0, 10) };
        _chkTrigFieldZoom      = MakeCheck("原野镜头变焦对称阻尼 (L2/R2 · 默认关)", false);
        _chkTrigPhotoZoom      = MakeCheck("拍照模式相机变焦环阻尼 (L2/R2 对称)", true);
        _chkTrigAlchemy        = MakeCheck("炼金调合微动段落 (L2/R2 对称 · 防误触投料)", true);
        _chkTrigBattle         = MakeCheck("战斗双重触发保险扳机 (L2 Dual Trigger · R2 关)", true);
        _chkTrigBattleDgOnly   = MakeCheck("仅 DG 满 100% 时上膛 L2（战斗平时双扳机全松）", false);
        _chkTrigCustomMinigame = MakeCheck("自定义改键兼容：大采集小游戏启用 R2 特效", false);
        ug.Children.Add(_chkTrigFieldZoom); ug.Children.Add(_chkTrigPhotoZoom);
        ug.Children.Add(_chkTrigAlchemy);   ug.Children.Add(_chkTrigBattle);
        ug.Children.Add(_chkTrigBattleDgOnly); ug.Children.Add(_chkTrigCustomMinigame);
        trigSp.Children.Add(ug);

        trigSp.Children.Add(new TextBlock { Text = "立即试拉扳机手感（持续 4 秒，按手柄 L2 / R2 体验）：", Foreground = TextMuted, FontSize = 12, Margin = new Thickness(0, 4, 0, 4) });
        var wp = new WrapPanel();
        wp.Children.Add(MakeButton("战斗双重触发保险 (L2)", false, (_, _) => _bridge.TestTrigger(2,55,118,135,0, 0,0,0,0,0, 4.0f)));
        wp.Children.Add(MakeButton("DG 满槽上膛强段 (L2)", false, (_, _) => _bridge.TestTrigger(2,40,132,215,0, 0,0,0,0,0, 4.0f)));
        wp.Children.Add(MakeButton("炼金调合对称咔哒 (L2+R2)", false, (_, _) => _bridge.TestTrigger(2,42,96,105,0, 2,42,96,105,0, 4.0f)));
        wp.Children.Add(MakeButton("相机变焦对称阻尼 (L2+R2)", false, (_, _) => _bridge.TestTrigger(4,1,4,0,0, 4,1,4,0,0, 4.0f)));
        wp.Children.Add(MakeButton("自定义弹弓弹性拉弦 (R2)", false, (_, _) => _bridge.TestTrigger(0,0,0,0,0, 3,2,7,6,5, 4.0f)));
        wp.Children.Add(MakeButton("释放所有扳机阻力", true, (_, _) => _bridge.TestTrigger(0,0,0,0,0, 0,0,0,0,0, 0.5f)));
        trigSp.Children.Add(wp);
        sp.Children.Add(MakeCard(trigSp));

        var lightSp = new StackPanel();
        lightSp.Children.Add(new TextBlock { Text = "手柄灯条配色 (Lightbar RGB)", FontSize = 14, FontWeight = FontWeights.SemiBold, Foreground = AccentGold, Margin = new Thickness(0, 0, 0, 8) });
        _chkLightEnable  = MakeCheck("启用 DualSense 灯条控制");
        _chkLightDynamic = MakeCheck("动态联动（随晴/雨/雷/雪、炼金大锅、战斗、破盾闪光自动变色）");
        lightSp.Children.Add(_chkLightEnable);
        lightSp.Children.Add(_chkLightDynamic);
        lightSp.Children.Add(MakeSliderRow("灯条亮度", 0, 1.0, 0.75, AccentGold, out _sldLightBright, out _txtLightBright));

        lightSp.Children.Add(new TextBlock { Text = "静态自定义 RGB（关闭动态联动时生效）：", Foreground = TextMuted, FontSize = 12, Margin = new Thickness(0, 8, 0, 4) });
        var rgb = new UniformGrid { Columns = 3 };
        _sldLightR = new Slider { Minimum = 0, Maximum = 255, Value = 90, IsMoveToPointEnabled = true }; _sldLightR.ValueChanged += OnConfigControlChanged;
        _sldLightG = new Slider { Minimum = 0, Maximum = 255, Value = 180, IsMoveToPointEnabled = true }; _sldLightG.ValueChanged += OnConfigControlChanged;
        _sldLightB = new Slider { Minimum = 0, Maximum = 255, Value = 255, IsMoveToPointEnabled = true }; _sldLightB.ValueChanged += OnConfigControlChanged;
        DockPanel mkRgb(string lbl, SolidColorBrush br, Slider s)
        {
            var d = new DockPanel { Margin = new Thickness(0, 0, 10, 0) };
            d.Children.Add(new TextBlock { Text = lbl, Foreground = br, VerticalAlignment = VerticalAlignment.Center });
            d.Children.Add(s); return d;
        }
        rgb.Children.Add(mkRgb("R ", AccentRed, _sldLightR));
        rgb.Children.Add(mkRgb("G ", AccentGreen, _sldLightG));
        rgb.Children.Add(mkRgb("B ", AccentCyan, _sldLightB));
        lightSp.Children.Add(rgb);

        var simWp = new WrapPanel { Margin = new Thickness(0, 8, 0, 0) };
        simWp.Children.Add(MakeButton("模拟晴天暖金", false, (_, _) => _bridge.SimulateSe(1705)));
        simWp.Children.Add(MakeButton("模拟雨天蔚蓝", false, (_, _) => _bridge.SimulateSe(1707)));
        simWp.Children.Add(MakeButton("模拟雷暴紫闪", false, (_, _) => _bridge.SimulateSe(1708)));
        simWp.Children.Add(MakeButton("模拟雪地冰青", false, (_, _) => _bridge.SimulateSe(1709)));
        simWp.Children.Add(MakeButton("模拟炼金琥珀", false, (_, _) => _bridge.SimulateMode(4)));
        simWp.Children.Add(MakeButton("模拟拍照冰白", false, (_, _) => _bridge.SimulateMode(12)));
        simWp.Children.Add(MakeButton("模拟战斗绯红", false, (_, _) => _bridge.SimulateMode(3)));
        simWp.Children.Add(MakeButton("模拟 DG 100% 上膛", false, (_, _) => _bridge.SimulateSe(1117)));
        simWp.Children.Add(MakeButton("试闪品红灯条", true, (_, _) => _bridge.TestLightbar(255, 60, 230, 1.8f)));
        simWp.Children.Add(MakeButton("试听扬声器炼金钟声", true, (_, _) => _bridge.TestPreset(FindPreset("HP_MIX_GREAT_SUCCESS"), 0.95f, 0f)));
        lightSp.Children.Add(simWp);
        sp.Children.Add(MakeCard(lightSp));

        return new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Content = sp };
    }

    private UIElement BuildTestPadTab()
    {
        var sp = new StackPanel { Margin = new Thickness(0, 8, 6, 0) };
        var groups = new (string Title, (string Label, string Preset, float Gain)[] Items)[]
        {
            ("炼金调合 (Alchemy Synthesis)", new[]
            {
                ("放置面板 (清脆咔哒)", "HP_MIX_PUT", 0.85f),
                ("旋转面板 (精细微触)", "HP_MIX_ROTATE", 0.70f),
                ("连结加成 (立体声晶振)", "HP_MIX_LINK", 0.90f),
                ("效果等级提升", "HP_MIX_LVUP", 0.90f),
                ("大锅搅拌冒泡", "HP_MIX_POT_STIR", 0.85f),
                ("协力技能共振", "HP_MIX_COOP", 0.95f),
                ("调合完成", "HP_MIX_COMPLETE", 0.95f),
                ("炼金大成功爆发", "HP_MIX_GREAT_SUCCESS", 1.00f),
            }),
            ("战斗打击与大招 (Combat & Dual Trigger)", new[]
            {
                ("轻击", "HP_HIT_LIGHT", 0.75f),
                ("中击", "HP_HIT_MEDIUM", 0.85f),
                ("重击", "HP_HIT_HEAVY", 0.95f),
                ("暴击双段冲击", "HP_HIT_CRITICAL", 1.00f),
                ("防御格挡 (偏左)", "HP_GUARD_BLOCK", 0.90f),
                ("援护防御重盾", "HP_SUPPORT_GUARD", 0.95f),
                ("护盾破碎 Aura Break", "HP_AURA_BREAK", 1.00f),
                ("双人联手 Twin Action", "HP_TWIN_ACTION", 0.95f),
                ("双重触发蓄力", "HP_DUAL_TRIGGER_CHARGE", 0.90f),
                ("双重触发终结爆裂", "HP_DUAL_TRIGGER_CLIMAX", 1.00f),
                ("击掌 High Five", "HP_HIGH_FIVE", 0.90f),
            }),
            ("元素魔法与炸弹 (Elemental Magic)", new[]
            {
                ("火焰爆裂", "HP_MAGIC_FIRE", 0.90f),
                ("冰晶碎裂", "HP_MAGIC_ICE", 0.88f),
                ("雷电轰鸣", "HP_MAGIC_THUNDER", 0.95f),
                ("狂风立体声扫掠", "HP_MAGIC_WIND", 0.88f),
                ("柔和治愈波", "HP_MAGIC_HEAL", 0.72f),
                ("中型炸弹", "HP_EXPLOSION_MED", 0.90f),
                ("超大型爆炸", "HP_EXPLOSION_BIG", 1.00f),
            }),
            ("探索、采集、脚步与天气 (Field & Weather)", new[]
            {
                ("敲击岩石", "HP_GATHER_ROCK", 0.92f),
                ("敲击水晶", "HP_GATHER_CRYSTAL", 0.90f),
                ("开启宝箱", "HP_GATHER_TREASURE", 0.95f),
                ("弹弓发射", "HP_SLINGSHOT_FIRE", 0.88f),
                ("鱼咬钩拉扯", "HP_FISHING_BITE", 0.90f),
                ("草地脚步", "HP_FOOT_GRASS", 0.60f),
                ("石板脚步", "HP_FOOT_STONE", 0.65f),
                ("水洼脚步", "HP_FOOT_WATER", 0.72f),
                ("雪地吱呀脚步", "HP_FOOT_SNOW", 0.70f),
                ("梦境天气切换", "HP_WEATHER_SWITCH", 0.88f),
                ("雷雨轰鸣", "HP_WEATHER_THUNDER", 0.95f),
                ("升级欢呼", "HP_LEVEL_UP", 0.92f),
            }),
        };

        foreach (var (title, items) in groups)
        {
            var inner = new StackPanel();
            inner.Children.Add(new TextBlock { Text = title, FontSize = 14, FontWeight = FontWeights.SemiBold, Foreground = AccentCyan, Margin = new Thickness(0, 0, 0, 8) });
            var wp = new WrapPanel();
            foreach (var (label, preset, gain) in items)
            {
                int p = FindPreset(preset);
                float g = gain;
                wp.Children.Add(MakeButton(label, false, (_, _) => _bridge.TestPreset(p, g, 0f)));
            }
            inner.Children.Add(wp);
            sp.Children.Add(MakeCard(inner));
        }

        return new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Content = sp };
    }

    private UIElement BuildEventsTab()
    {
        var g = new Grid { Margin = new Thickness(0, 8, 0, 0) };
        g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        g.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        var bar = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 8) };
        _chkPauseLog = MakeCheck("暂停滚动", false, false); _chkPauseLog.Margin = new Thickness(0, 0, 14, 0);
        _chkShowSuppressed = MakeCheck("显示已屏蔽/未映射事件（调试用）", false, true); _chkShowSuppressed.Margin = new Thickness(0, 0, 14, 0);
        bar.Children.Add(_chkPauseLog);
        bar.Children.Add(_chkShowSuppressed);
        bar.Children.Add(MakeButton("清空列表", false, (_, _) => { _allEvents.Clear(); _filteredEvents.Clear(); }));
        bar.Children.Add(new TextBlock { Text = "筛选关键字：", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(14, 0, 6, 0), Foreground = TextMuted });
        _txtFilter = new TextBox { Width = 180, Height = 26, Background = BrushOf(0x12, 0x18, 0x26), Foreground = TextMain, BorderBrush = BorderSubtle, Padding = new Thickness(6, 3, 6, 3) };
        _txtFilter.TextChanged += (_, _) => RebuildFilter();
        bar.Children.Add(_txtFilter);
        Grid.SetRow(bar, 0);
        g.Children.Add(bar);

        _eventGrid = new DataGrid
        {
            AutoGenerateColumns = false,
            IsReadOnly = true,
            ItemsSource = _filteredEvents,
            Background = BrushOf(0x12, 0x17, 0x24),
            Foreground = TextMain,
            RowBackground = BrushOf(0x16, 0x1D, 0x2D),
            AlternatingRowBackground = BrushOf(0x1B, 0x23, 0x36),
            BorderBrush = BorderSubtle,
            GridLinesVisibility = DataGridGridLinesVisibility.Horizontal,
            HorizontalGridLinesBrush = BrushOf(0x22, 0x2C, 0x42),
            HeadersVisibility = DataGridHeadersVisibility.Column,
            SelectionMode = DataGridSelectionMode.Single
        };
        var hdrStyle = new Style(typeof(DataGridColumnHeader));
        hdrStyle.Setters.Add(new Setter(Control.BackgroundProperty, BgCardAlt));
        hdrStyle.Setters.Add(new Setter(Control.ForegroundProperty, AccentGold));
        hdrStyle.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(8, 6, 8, 6)));
        hdrStyle.Setters.Add(new Setter(Control.FontWeightProperty, FontWeights.SemiBold));
        _eventGrid.ColumnHeaderStyle = hdrStyle;

        void addCol(string h, string prop, double w) =>
            _eventGrid.Columns.Add(new DataGridTextColumn { Header = h, Binding = new Binding(prop), Width = w });
        addCol("时间", "TimeStr", 88);
        addCol("来源", "Source", 64);
        addCol("SE_ID", "SeId", 60);
        addCol("游戏事件名", "Name", 265);
        addCol("分类", "Category", 96);
        addCol("触觉预设", "PresetName", 190);
        addCol("强度", "GainText", 68);
        _eventGrid.SelectionChanged += OnEventSelected;
        Grid.SetRow(_eventGrid, 1);
        g.Children.Add(_eventGrid);

        var ovBar = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        _txtSelectedSe = new TextBlock { Text = "点击上方任意 SE 事件即可定制专属触觉预设与强度", Foreground = AccentCyan, VerticalAlignment = VerticalAlignment.Center, Width = 280, TextTrimming = TextTrimming.CharacterEllipsis, Margin = new Thickness(0, 0, 10, 0) };
        _chkOvEnable = MakeCheck("启用", true, false); _chkOvEnable.Margin = new Thickness(0, 0, 10, 0);
        _cmbOvPreset = new ComboBox { Width = 195, Height = 26, Margin = new Thickness(0, 0, 10, 0) };
        for (int i = 0; i < PresetNames.Length; i++) _cmbOvPreset.Items.Add($"{i}: {PresetNames[i]}");
        _cmbOvPreset.SelectedIndex = 0;
        _sldOvGain = new Slider { Width = 110, Minimum = 0, Maximum = 1.8, Value = 0.85, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0), IsMoveToPointEnabled = true };
        ovBar.Children.Add(_txtSelectedSe); ovBar.Children.Add(_chkOvEnable); ovBar.Children.Add(_cmbOvPreset); ovBar.Children.Add(_sldOvGain);
        ovBar.Children.Add(MakeButton("试震", false, (_, _) => { if (_cmbOvPreset.SelectedIndex > 0) _bridge.TestPreset(_cmbOvPreset.SelectedIndex, (float)_sldOvGain.Value, 0f); }));
        ovBar.Children.Add(MakeButton("保存单事件覆写", true, OnSaveOverride));
        var ovCard = MakeCard(ovBar, new Thickness(10));
        ovCard.Margin = new Thickness(0, 8, 0, 0);
        Grid.SetRow(ovCard, 2);
        g.Children.Add(ovCard);

        return g;
    }

    private void OnPollTick(object? sender, EventArgs e)
    {
        var st = _bridge.Poll(_needInitialConfig);
        if (st.GameConnected != _wasGameConnected)
        {
            _wasGameConnected = st.GameConnected;
            _needInitialConfig = true;
        }
        if (st.ConfigJson != null)
        {
            LoadConfigToUi(st.ConfigJson);
            _needInitialConfig = false;
        }

        if (st.GameConnected)
        {
            _gameConnBadge.Background = BrushOf(22, 68, 46);
            _gameConnText.Foreground = AccentGreen;
            _gameConnText.Text = st.HooksActive ? "游戏已联机 · 事件 Hook 运行中" : "游戏已联机 · 等待引擎初始化";
        }
        else
        {
            _gameConnBadge.Background = BrushOf(42, 49, 66);
            _gameConnText.Foreground = TextMuted;
            _gameConnText.Text = "离线试震调参模式（启动游戏自动联机）";
        }

        string relaySuffix = st.HidRelayed ? " · 面板桥接" : "";
        if (st.Conn == 1)
        {
            _dsConnBadge.Background = BrushOf(23, 56, 84);
            _dsConnText.Foreground = AccentCyan;
            _dsConnText.Text = (st.IsEdge ? "DualSense Edge (USB" : "PS5 DualSense (USB") + relaySuffix + ")";
        }
        else if (st.Conn == 2)
        {
            _dsConnBadge.Background = BrushOf(56, 42, 92);
            _dsConnText.Foreground = BrushOf(196, 181, 253);
            _dsConnText.Text = (st.IsEdge ? "DualSense Edge (蓝牙" : "PS5 DualSense (蓝牙") + relaySuffix + ")";
        }
        else
        {
            _dsConnBadge.Background = BrushOf(74, 28, 34);
            _dsConnText.Foreground = AccentRed;
            _dsConnText.Text = "手柄未连接";
        }

        if (st.HdAudio)
        {
            _hdAudioBadge.Background = BrushOf(72, 54, 22);
            _hdAudioText.Foreground = AccentGold;
            _hdAudioText.Text = "4声道 48kHz HD 触觉已激活";
        }
        else
        {
            _hdAudioBadge.Background = BrushOf(42, 49, 66);
            _hdAudioText.Foreground = TextMuted;
            _hdAudioText.Text = "HID 双马达回退模式";
        }

        _modeText.Text = (st.ModeName == "Battle" && st.DgArmed) ? "Battle (DG满槽上膛)" : st.ModeName;
        _weatherText.Text = st.WeatherName;
        _eventCountText.Text = st.TotalEvents.ToString();
        _meterL.Value = Math.Clamp(st.EnvL, 0f, 1f);
        _meterR.Value = Math.Clamp(st.EnvR, 0f, 1f);
        _lightSwatch.Background = BrushOf(st.LightR, st.LightG, st.LightB);

        if (st.NewEvents.Count > 0 && _chkPauseLog.IsChecked != true)
        {
            string flt = _txtFilter.Text.Trim();
            foreach (var ev in st.NewEvents)
            {
                _allEvents.Insert(0, ev);
                while (_allEvents.Count > 300) _allEvents.RemoveAt(_allEvents.Count - 1);
                if (MatchesFilter(ev, flt))
                {
                    _filteredEvents.Insert(0, ev);
                    while (_filteredEvents.Count > 300) _filteredEvents.RemoveAt(_filteredEvents.Count - 1);
                }
            }
        }
    }

    private static bool MatchesFilter(EventLogItem ev, string flt)
    {
        if (string.IsNullOrEmpty(flt)) return true;
        return ev.Name.Contains(flt, StringComparison.OrdinalIgnoreCase)
            || ev.PresetName.Contains(flt, StringComparison.OrdinalIgnoreCase)
            || ev.Category.Contains(flt, StringComparison.OrdinalIgnoreCase)
            || ev.SeId.ToString().Contains(flt);
    }

    private void RebuildFilter()
    {
        string flt = _txtFilter.Text.Trim();
        _filteredEvents.Clear();
        foreach (var ev in _allEvents)
            if (MatchesFilter(ev, flt)) _filteredEvents.Add(ev);
    }

    private void LoadConfigToUi(JsonObject cfg)
    {
        _suppressUiEvents = true;
        try
        {
            _chkEnabled.IsChecked = cfg["enabled"]?.GetValue<bool>() ?? true;
            _chkUsbHd.IsChecked = cfg["preferUsbHdAudio"]?.GetValue<bool>() ?? true;
            _chkSpeaker.IsChecked = cfg["enableSpeaker"]?.GetValue<bool>() ?? true;
            _chkSuppressNative.IsChecked = cfg["suppressNativeXInputRumble"]?.GetValue<bool>() ?? true;
            _chkCameraQuake.IsChecked = cfg["enableCameraQuake"]?.GetValue<bool>() ?? true;
            _chkStereoFoot.IsChecked = cfg["enableStereoFootsteps"]?.GetValue<bool>() ?? true;
            _chkWeatherRain.IsChecked = cfg["enableWeatherAmbience"]?.GetValue<bool>() ?? true;
            _chkShowSuppressed.IsChecked = cfg["debugLogEvents"]?.GetValue<bool>() ?? false;

            _sldMaster.Value = cfg["masterGain"]?.GetValue<double>() ?? 0.85;
            _sldSpeaker.Value = cfg["speakerVolume"]?.GetValue<double>() ?? 0.65;
            _sldTrigger.Value = cfg["triggerStrength"]?.GetValue<double>() ?? 0.80;
            _sldQuake.Value = cfg["cameraQuakeGain"]?.GetValue<double>() ?? 0.75;
            _sldNative.Value = cfg["nativeRumbleGain"]?.GetValue<double>() ?? 0.70;

            _chkTrigEnable.IsChecked = cfg["enableAdaptiveTriggers"]?.GetValue<bool>() ?? true;
            _chkTrigFieldZoom.IsChecked = cfg["triggerFieldCameraZoom"]?.GetValue<bool>() ?? false;
            _chkTrigPhotoZoom.IsChecked = cfg["triggerPhotoZoom"]?.GetValue<bool>() ?? true;
            _chkTrigAlchemy.IsChecked = cfg["triggerAlchemyDetent"]?.GetValue<bool>() ?? true;
            _chkTrigBattle.IsChecked = cfg["triggerBattleDualTrigger"]?.GetValue<bool>() ?? true;
            _chkTrigBattleDgOnly.IsChecked = cfg["triggerBattleDgOnly"]?.GetValue<bool>() ?? false;
            _chkTrigCustomMinigame.IsChecked = cfg["triggerCustomMinigameR2"]?.GetValue<bool>() ?? false;

            _chkLightEnable.IsChecked = cfg["enableLightbar"]?.GetValue<bool>() ?? true;
            _chkLightDynamic.IsChecked = cfg["lightbarDynamic"]?.GetValue<bool>() ?? true;
            _sldLightBright.Value = cfg["lightbarBrightness"]?.GetValue<double>() ?? 0.75;
            _sldLightR.Value = cfg["customLightbarR"]?.GetValue<int>() ?? 90;
            _sldLightG.Value = cfg["customLightbarG"]?.GetValue<int>() ?? 180;
            _sldLightB.Value = cfg["customLightbarB"]?.GetValue<int>() ?? 255;

            if (cfg["categoryEnabled"] is JsonArray ce)
                for (int i = 1; i < 9 && i < ce.Count; i++)
                    if (_catChecks[i] != null) _catChecks[i].IsChecked = ce[i]?.GetValue<bool>() ?? true;
            if (cfg["categoryGain"] is JsonArray cg)
                for (int i = 1; i < 9 && i < cg.Count; i++)
                    if (_catSliders[i] != null) _catSliders[i].Value = cg[i]?.GetValue<double>() ?? 1.0;

            UpdateSliderLabels();
        }
        finally { _suppressUiEvents = false; }
    }

    private void UpdateSliderLabels()
    {
        _txtMaster.Text = $"{_sldMaster.Value * 100:0}%";
        _txtSpeaker.Text = $"{_sldSpeaker.Value * 100:0}%";
        _txtTrigger.Text = $"{_sldTrigger.Value * 100:0}%";
        _txtQuake.Text = $"{_sldQuake.Value * 100:0}%";
        _txtNative.Text = $"{_sldNative.Value * 100:0}%";
        _txtLightBright.Text = $"{_sldLightBright.Value * 100:0}%";
        for (int i = 1; i < 9; i++)
            if (_catLabels[i] != null && _catSliders[i] != null)
                _catLabels[i].Text = $"{_catSliders[i].Value * 100:0}%";
    }

    private JsonObject BuildConfigJson()
    {
        var ce = new JsonArray { false };
        var cg = new JsonArray { 0.0 };
        for (int i = 1; i < 9; i++)
        {
            ce.Add(_catChecks[i]?.IsChecked == true);
            cg.Add(Math.Round(_catSliders[i]?.Value ?? 1.0, 3));
        }
        return new JsonObject
        {
            ["enabled"] = _chkEnabled.IsChecked == true,
            ["preferUsbHdAudio"] = _chkUsbHd.IsChecked == true,
            ["suppressNativeXInputRumble"] = _chkSuppressNative.IsChecked == true,
            ["enableCameraQuake"] = _chkCameraQuake.IsChecked == true,
            ["enableAdaptiveTriggers"] = _chkTrigEnable.IsChecked == true,
            ["enableLightbar"] = _chkLightEnable.IsChecked == true,
            ["enableSpeaker"] = _chkSpeaker.IsChecked == true,
            ["enableWeatherAmbience"] = _chkWeatherRain.IsChecked == true,
            ["enableStereoFootsteps"] = _chkStereoFoot.IsChecked == true,
            ["debugLogEvents"] = _chkShowSuppressed.IsChecked == true,
            ["masterGain"] = Math.Round(_sldMaster.Value, 3),
            ["speakerVolume"] = Math.Round(_sldSpeaker.Value, 3),
            ["triggerStrength"] = Math.Round(_sldTrigger.Value, 3),
            ["lightbarBrightness"] = Math.Round(_sldLightBright.Value, 3),
            ["cameraQuakeGain"] = Math.Round(_sldQuake.Value, 3),
            ["nativeRumbleGain"] = Math.Round(_sldNative.Value, 3),
            ["triggerFieldCameraZoom"] = _chkTrigFieldZoom.IsChecked == true,
            ["triggerPhotoZoom"] = _chkTrigPhotoZoom.IsChecked == true,
            ["triggerAlchemyDetent"] = _chkTrigAlchemy.IsChecked == true,
            ["triggerBattleDualTrigger"] = _chkTrigBattle.IsChecked == true,
            ["triggerBattleDgOnly"] = _chkTrigBattleDgOnly.IsChecked == true,
            ["triggerCustomMinigameR2"] = _chkTrigCustomMinigame.IsChecked == true,
            ["lightbarDynamic"] = _chkLightDynamic.IsChecked == true,
            ["customLightbarR"] = (int)Math.Round(_sldLightR.Value),
            ["customLightbarG"] = (int)Math.Round(_sldLightG.Value),
            ["customLightbarB"] = (int)Math.Round(_sldLightB.Value),
            ["categoryEnabled"] = ce,
            ["categoryGain"] = cg
        };
    }

    private void OnConfigControlChanged(object sender, RoutedEventArgs e)
    {
        if (_suppressUiEvents || !IsLoaded) return;
        UpdateSliderLabels();
        _bridge.ApplyConfig(BuildConfigJson(), false);
    }

    private void OnSaveConfig(object sender, RoutedEventArgs e)
    {
        _bridge.ApplyConfig(BuildConfigJson(), true);
        _statusFooter.Text = $"已于 {DateTime.Now:HH:mm:ss} 保存配置到磁盘！";
    }

    private void OnResetDefaults(object sender, RoutedEventArgs e)
    {
        var def = new JsonObject
        {
            ["enabled"] = true, ["preferUsbHdAudio"] = true, ["suppressNativeXInputRumble"] = true,
            ["enableCameraQuake"] = true, ["enableAdaptiveTriggers"] = true, ["enableLightbar"] = true,
            ["enableSpeaker"] = true, ["enableWeatherAmbience"] = true, ["enableStereoFootsteps"] = true, ["debugLogEvents"] = false,
            ["masterGain"] = 0.85, ["speakerVolume"] = 0.65, ["triggerStrength"] = 0.80, ["lightbarBrightness"] = 0.85,
            ["cameraQuakeGain"] = 0.75, ["nativeRumbleGain"] = 0.70,
            ["triggerFieldCameraZoom"] = false, ["triggerPhotoZoom"] = true,
            ["triggerAlchemyDetent"] = true, ["triggerBattleDualTrigger"] = true,
            ["triggerBattleDgOnly"] = false, ["triggerCustomMinigameR2"] = false,
            ["lightbarDynamic"] = true, ["customLightbarR"] = 90, ["customLightbarG"] = 180, ["customLightbarB"] = 255,
            ["categoryEnabled"] = new JsonArray { false, true, true, true, true, true, true, true, true },
            ["categoryGain"] = new JsonArray { 0.0, 1.0, 1.0, 0.95, 0.90, 0.50, 0.65, 0.45, 0.90 }
        };
        LoadConfigToUi(def);
        _bridge.ApplyConfig(def, true);
        _statusFooter.Text = "已恢复推荐默认手感并保存。";
    }

    private void OnEventSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_eventGrid.SelectedItem is EventLogItem item && item.SeId >= 0)
        {
            _selectedSeId = item.SeId;
            _txtSelectedSe.Text = $"#{item.SeId} {item.Name}";
            _chkOvEnable.IsChecked = !item.Suppressed;
            if (item.Preset >= 0 && item.Preset < _cmbOvPreset.Items.Count)
                _cmbOvPreset.SelectedIndex = item.Preset;
            _sldOvGain.Value = item.Gain > 0 ? Math.Clamp(item.Gain, 0.1, 1.8) : 0.85;
        }
    }

    private void OnSaveOverride(object sender, RoutedEventArgs e)
    {
        if (_selectedSeId < 0) return;
        int p = Math.Max(0, _cmbOvPreset.SelectedIndex);
        _bridge.SetSeOverride(_selectedSeId, _chkOvEnable.IsChecked == true, p, (float)_sldOvGain.Value);
        _statusFooter.Text = $"已保存单事件覆写：SE #{_selectedSeId} -> {PresetNames[p]} ({_sldOvGain.Value * 100:0}%)";
    }
}
