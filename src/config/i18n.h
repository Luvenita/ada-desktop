#pragma once
// Ada's own UI language (Turkish / English), independent of the Windows display language.

namespace ada {

#define ADA_STRINGS(X)                                                                                      \
    X(WiFi, "Wi-Fi", "Wi-Fi")                                                                               \
    X(On, "On", "Açık")                                                                                     \
    X(Off, "Off", "Kapalı")                                                                                 \
    X(Bluetooth, "Bluetooth", "Bluetooth")                                                                  \
    X(AirplaneMode, "Airplane mode", "Uçak modu")                                                           \
    X(Display, "Display", "Ekran")                                                                          \
    X(Sound, "Sound", "Ses")                                                                                \
    X(EditControls, "Edit Controls", "Denetimleri Düzenle")                                                 \
    X(Reset, "Reset", "Sıfırla")                                                                            \
    X(Done, "Done", "Bitti")                                                                                \
    X(FocusTimer, "Focus timer", "Odak zamanlayıcı")                                                        \
    X(Mute, "Mute", "Sessiz")                                                                               \
    X(Output, "Output", "Çıkış")                                                                            \
    X(LoadingDevices, "Loading devices...", "Cihazlar yükleniyor...")                                       \
    X(AddConnectDevice, "Add / connect device...", "Cihaz ekle / bağlan...")                                \
    X(Paired, "Paired", "Eşleştirildi")                                                                     \
    X(Connected, "Connected", "Bağlı")                                                                      \
    X(NoDevices, "No paired devices", "Eşleşmiş cihaz yok")                                                 \
    X(NetworkSettings, "Network settings...", "Ağ ayarları...")                                             \
    X(NoNetworks, "No networks found", "Ağ bulunamadı")                                                     \
    X(Scanning, "Scanning...", "Taranıyor...")                                                              \
    X(NotPlaying, "Not playing", "Çalmıyor")                                                                \
    X(NoLyrics, "No lyrics found", "Şarkı sözü bulunamadı")                                                 \
    X(LoadingLyrics, "Loading lyrics...", "Sözler yükleniyor...")                                           \
    X(Battery, "Battery", "Pil")                                                                            \
    X(Charging, "Charging", "Şarj oluyor")                                                                  \
    X(PluggedIn, "Plugged in", "Prize takılı")                                                              \
    X(OnBattery, "On battery", "Pilde")                                                                     \
    X(FullyCharged, "Fully charged", "Tamamen dolu")                                                        \
    X(LowBattery, "Low battery", "Düşük pil")                                                               \
    X(Remaining, "remaining", "kaldı")                                                                      \
    X(PowerSettings, "Battery settings...", "Pil ayarları...")                                              \
    X(Sleep, "Sleep", "Uyku")                                                                               \
    X(Restart, "Restart", "Yeniden başlat")                                                                 \
    X(ShutDown, "Shut down", "Kapat")                                                                       \
    X(SignOut, "Sign out", "Oturumu kapat")                                                                 \
    X(Lock, "Lock", "Kilitle")                                                                              \
    X(AdaSettings, "Ada Settings...", "Ada Ayarları...")                                                    \
    X(FileShelf, "File Shelf", "Dosya Rafı")                                                                \
    X(Quit, "Quit Ada", "Ada'dan Çık")                                                                      \
    X(DropFilesHere, "Drop files here", "Dosyaları buraya bırak")                                           \
    X(ShelfEmpty, "Shelf is empty", "Raf boş")                                                              \
    X(ClearShelf, "Clear", "Temizle")                                                                       \
    X(Files, "files", "dosya")                                                                              \
    X(Today, "Today", "Bugün")                                                                              \
    X(AddNote, "Add a note...", "Not ekle...")                                                              \
    X(QuickNote, "Write a note...", "Not yaz...")                                                           \
    X(NoNotes, "No notes for this day", "Bu güne not yok")                                                  \
    X(Timer, "Timer", "Zamanlayıcı")                                                                        \
    X(TimerDone, "Time's up", "Süre doldu")                                                                 \
    X(ScreenSnip, "Screen snip", "Ekran alıntısı")                                                          \
    X(DoNotDisturb, "Do Not Disturb", "Rahatsız Etmeyin")                                                   \
    X(General, "General", "Genel")                                                                          \
    X(Appearance, "Appearance", "Görünüm")                                                                  \
    X(About, "About", "Hakkında")                                                                           \
    X(Theme, "THEME", "TEMA")                                                                               \
    X(DarkMode, "Dark mode", "Koyu mod")                                                                    \
    X(DarkModeDesc, "Turn off to use the light appearance in the settings window.",                         \
      "Ayarlar penceresinde açık görünümü kullanmak için kapatın.")                                         \
    X(Language, "LANGUAGE", "DİL")                                                                          \
    X(LanguageDesc, "Language for the settings window and the island. Windows is not affected.",            \
      "Ayarlar penceresi ve island için dil. Windows dili etkilenmez.")                                     \
    X(IslandThemeTitle, "Island Theme", "Island Teması")                                                    \
    X(IslandThemeDesc, "Gradient, frosted glass or solid black for the menu, player and shelf.", \
      "Menü, müzik çalar ve dosya rafı için Gradyan, Buzlu cam veya tam siyah seçin.")                      \
    X(Gradient, "Gradient", "Gradyan")                                                                      \
    X(FrostedGlass, "Frosted glass", "Buzlu cam")                                                           \
    X(FullBlack, "Full black", "Tam siyah")                                                                 \
    X(IslandStyleTitle, "ISLAND STYLE", "ISLAND STİLİ")                                                     \
    X(DynamicIsland, "Dynamic Island", "Dynamic Island")                                                    \
    X(DynamicIslandDesc, "Floats above the screen in a pill shape.", "Ekranın üstünde hap şeklinde süzülür.")\
    X(Notch, "Notch", "Çentik")                                                                             \
    X(NotchDesc, "Attached to the top edge of the screen with curved left and right sides.",                \
      "Ekranın üst kenarına yapışık, sağ ve sol yanları kavisli.")                                          \
    X(Tab, "Tab", "Sekme")                                                                                  \
    X(TabDesc, "Attaches to the top edge with slightly curved upper corners.",                              \
      "Üst kenara yapışır, üst köşeleri hafif kavisli.")                                                    \
    X(IslandSizeTitle, "ISLAND SIZE", "ISLAND BOYUTU")                                                      \
    X(Small, "Small", "Küçük")                                                                              \
    X(Medium, "Medium", "Orta")                                                                             \
    X(Large, "Large", "Büyük")                                                                              \
    X(Behavior, "BEHAVIOR", "DAVRANIŞ")                                                                     \
    X(ColorMatch, "Album color matching", "Albüm rengi uyumu")                                              \
    X(ColorMatchDesc, "Tint the equalizer and accents with the artwork colour.",                            \
      "Ekolayzer ve vurguları albüm kapağının rengine boyar.")                                              \
    X(LyricsSetting, "Synced lyrics", "Senkron şarkı sözleri")                                              \
    X(LyricsDesc, "Fetches lyrics from LRCLIB (sends song title and artist).",                              \
      "Sözleri LRCLIB'den alır (şarkı adı ve sanatçı gönderilir).")                                         \
    X(HoverExpand, "Expand island on hover", "Üzerine gelince island'ı aç")                                 \
    X(HoverExpandDesc, "Otherwise the island opens with a click.", "Kapalıysa island tıklayınca açılır.")   \
    X(BatteryActivity, "Battery activity", "Pil etkinliği")                                                 \
    X(BatteryActivityDesc, "Show charging and low battery in the island.",                                  \
      "Şarj ve düşük pil durumunu island'da göster.")                                                       \
    X(BatteryPercent, "Battery percentage in menu bar", "Menü çubuğunda pil yüzdesi")                       \
    X(Clock24, "24-hour clock", "24 saat biçimi")                                                           \
    X(System, "SYSTEM", "SİSTEM")                                                                           \
    X(Taskbar, "Windows taskbar", "Windows görev çubuğu")                                                   \
    X(TaskbarDesc, "Ada's menu bar replaces the tray and clock.", "Ada'nın menü çubuğu tepsi ve saatin yerini alır.") \
    X(TaskbarShow, "Show", "Göster")                                                                        \
    X(TaskbarAutoHide, "Auto-hide", "Otomatik gizle")                                                       \
    X(TaskbarHide, "Hide", "Gizle")                                                                         \
    X(MenuBarSetting, "Menu bar", "Menü çubuğu")                                                           \
    X(MenuBarDesc, "Smart: slides away over maximised windows; rest the pointer on the top edge to show it.", "Akıllı: büyütülmüş pencerelerin üstünde gizlenir; imleci en üst kenarda bekletince görünür.") \
    X(Always, "Always", "Her zaman")                                                                       \
    X(Smart, "Smart", "Akıllı")                                                                            \
    X(InScreenshots, "Show in screenshots", "Ekran görüntülerinde göster")                                 \
    X(InScreenshotsDesc, "Menu bar and island appear in screenshots and recordings.", "Menü çubuğu ve Island ekran görüntülerinde ve kayıtlarda görünür.") \
    X(Dock, "Dock", "Dock")                                                                                \
    X(DockDesc, "Launch apps and switch between open windows.", "Uygulamaları başlat, açık pencereler arasında geç.") \
    X(DockMagnify, "Magnification", "Büyütme")                                                             \
    X(DockMagnifyDesc, "Icons grow under the pointer.", "Simgeler imlecin altında büyür.")                 \
    X(DockPreviews, "Window previews", "Pencere önizlemeleri")                                             \
    X(DockPreviewsDesc, "Live thumbnails when the pointer rests on an app.", "İmleç bir uygulamanın üstünde durunca canlı küçük resimler.") \
    X(StartMenu, "Start", "Başlat")                                                                        \
    X(RecycleBin, "Recycle Bin", "Geri Dönüşüm Kutusu")                                                    \
    X(NewWindow, "New window", "Yeni pencere")                                                             \
    X(ShowDesktop, "Show desktop", "Masaüstünü göster")                                                    \
    X(ReplaceStart, "Ada Start menu", "Ada Başlat menüsü")                                                 \
    X(ReplaceStartDesc, "The Win key and the Dock open Ada's Start menu.", "Win tuşu ve Dock, Ada'nın Başlat menüsünü açar.") \
    X(SearchPlaceholder, "Search apps, settings and files", "Uygulama, ayar veya dosya ara")               \
    X(Pinned, "Pinned", "Sabitlenmiş")                                                                     \
    X(AllApps, "All apps", "Tüm uygulamalar")                                                              \
    X(Back, "Back", "Geri")                                                                                \
    X(Recommended, "Recommended", "Önerilenler")                                                           \
    X(BestMatch, "Best match", "En iyi eşleşme")                                                           \
    X(Open, "Open", "Aç")                                                                                  \
    X(RunAsAdmin, "Run as administrator", "Yönetici olarak çalıştır")                                      \
    X(OpenFileLocation, "Open file location", "Dosya konumunu aç")                                         \
    X(PinToStart, "Pin to Start", "Başlat'a sabitle")                                                      \
    X(UnpinFromStart, "Unpin from Start", "Başlat'tan kaldır")                                             \
    X(Uninstall, "Uninstall", "Kaldır")                                                                    \
    X(App, "App", "Uygulama")                                                                              \
    X(NewlyInstalled, "Recently added", "Yeni yüklendi")                                                   \
    X(NoResults, "No results", "Sonuç yok")                                                                \
    X(JustNow, "Just now", "Az önce")                                                                      \
    X(Yesterday, "Yesterday", "Dün")                                                                       \
    X(FileExplorer, "File Explorer", "Dosya Gezgini")                                                      \
    X(RestartPc, "Restart", "Yeniden başlat")                                                              \
    X(ShutDownPc, "Shut down", "Bilgisayarı kapat")                                                        \
    X(LockPc, "Lock", "Kilitle")                                                                           \
    X(SignOutPc, "Sign out", "Oturumu kapat")                                                              \
    X(KeepInDock, "Keep in Dock", "Dock'ta tut")                                                          \
    X(RemoveFromDock, "Remove from Dock", "Dock'tan kaldır")                                              \
    X(CloseAllWindows, "Close all windows", "Tüm pencereleri kapat")                                       \
    X(OpenWindows, "Open Windows", "Açık Pencereler")                                                      \
    X(NoOpenWindows, "No open windows", "Açık pencere yok")                                                \
    X(ReplaceOsd, "Replace volume & media flyout", "Ses ve medya penceresini değiştir")                     \
    X(ReplaceOsdDesc, "Hides the Windows flyout; Ada's island shows volume instead.",                       \
      "Windows penceresini gizler; ses seviyesi island'da gösterilir.")                                     \
    X(WinAHook, "Win+A opens Control Center", "Win+A Kontrol Merkezi'ni açar")                              \
    X(WinAHookDesc, "Replaces the Windows Action Center shortcut.", "Windows İşlem Merkezi kısayolunun yerini alır.") \
    X(Autostart, "Start with Windows", "Windows ile başlat")                                                \
    X(AutostartDesc, "Launch Ada automatically when you sign in.", "Oturum açınca Ada'yı otomatik başlatır.")\
    X(FocusLength, "Focus length", "Odak süresi")                                                          \
    X(BreakLength, "Break length", "Mola süresi")                                                          \
    X(Focus, "Focus", "Odak")                                                                              \
    X(ReplaceOsdWin11, "Not available on Windows 11 22H2+: Windows does not let apps hide its flyout.",  \
      "Windows 11 22H2+ sürümünde kullanılamaz: Windows bu pencerenin gizlenmesine izin vermiyor.")          \
    X(FocusSound, "Focus end sound", "Odak bitiş sesi")                                                    \
    X(BreakSound, "Break end sound", "Mola bitiş sesi")                                                    \
    X(BreakMode, "Break", "Mola")                                                                          \
    X(AppDescription, "Ada Desktop Shell", "Ada Masaüstü Kabuğu")                                           \
    X(Version, "Version", "Sürüm")                                                                          \
    X(Credits, "Credits", "Teşekkürler")                                                                    \
    X(CreditsText, "Inter typeface (SIL OFL) · Fluent System Icons (MIT) · Lyrics by LRCLIB",               \
      "Inter yazı tipi (SIL OFL) · Fluent System Icons (MIT) · Şarkı sözleri: LRCLIB")                      \
    X(DataFolder, "Open data folder", "Veri klasörünü aç")                                                  \
    X(ControlCenter, "Control Center", "Kontrol Merkezi")                                                   \
    X(Volume, "Volume", "Ses düzeyi")                                                                       \
    X(Hours, "h", "sa")                                                                                     \
    X(Minutes, "min", "dk")

enum class S {
#define X(id, en, tr) id,
    ADA_STRINGS(X)
#undef X
    Count
};

const wchar_t* T(S id);

} // namespace ada
