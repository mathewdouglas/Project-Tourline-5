"""What a test needs on its command line to build the launcher (launcher/launcher.cpp and its window)."""
import pathlib
ROOT = pathlib.Path(__file__).resolve().parents[2]
WINDOW = [ROOT / p for p in ('launcher/ui/ui.cpp', 'src/gt5p_settings.cpp', 'src/gt5p_keymap.cpp')]
SOURCES = ' '.join(f'"{p}"' for p in WINDOW) + f' /I"{ROOT / "external/tomlplusplus"}"'   # after launcher.cpp, before /link
LIBS = 'shell32.lib ole32.lib oleaut32.lib comctl32.lib bcrypt.lib uuid.lib user32.lib winhttp.lib'
