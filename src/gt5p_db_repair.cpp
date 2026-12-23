/* A damaged system.db is set aside so the game builds a new one (issue #127).
 *
 * USRDIR/db/system.db holds the news, GT TV and the makers' museum pages. It is
 * not player progress: the game creates it when it is missing, and replaces it
 * when it cannot be read at all. One that opens but lacks its tables is never
 * replaced. The game then reports the failure ("[333]", with SQLite's code 1)
 * at every start, and the new car dealer waits for ever.
 *
 * On that message this leaves a mark beside the file and tells the player to
 * restart. The next start renames the file to system.db.damaged before the game
 * can open it. Nothing is deleted. GT5P_DB_REPAIR=0 turns it off. */
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" int cellfs_translate_path(const char* ps3_path, char* out, size_t out_size);
extern "C" void (*g_msgdialog_open_hook)(const char* text);   /* cellMsgDialog.c */
extern "C" void gt5p_debug_toast(const char* msg);            /* gt5p_shaderbusy.cpp */

namespace {
std::string s_db;
std::atomic<bool> s_marked{false};

void on_dialog(const char* text)
{
    /* The wording follows the language; the two codes do not. */
    if (!text || !strstr(text, "0x00000001 [333]")) return;
    /* The game shows it again and again: the notice stays up as long. */
    gt5p_debug_toast("News data is damaged: restart the game to repair it");
    if (s_marked.exchange(true)) return;
    FILE* f = fopen((s_db + ".rebuild").c_str(), "wb");
    if (f) fclose(f);
    fprintf(stderr, "[db-repair] the game cannot use system.db; %s\n",
            f ? "it is set aside at the next start" : "could not leave the mark for the next start");
}
}  // namespace

void gt5p_db_repair_init()
{
    const char* e = getenv("GT5P_DB_REPAIR");
    if (e && *e == '0') return;
    char path[1024];
    if (cellfs_translate_path("/dev_hdd0/game/" GT5P_TITLE_ID "/USRDIR/db/system.db", path, sizeof path) != 0) return;
    s_db = path;
    const std::string mark = s_db + ".rebuild", aside = s_db + ".damaged";
    if (GetFileAttributesA(mark.c_str()) != INVALID_FILE_ATTRIBUTES) {
        const bool gone = GetFileAttributesA(s_db.c_str()) == INVALID_FILE_ATTRIBUTES;
        const bool ok = gone || MoveFileExA(s_db.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING);
        fprintf(stderr, "[db-repair] system.db %s\n",
                ok ? "set aside as system.db.damaged; the game builds a new one" : "could not be renamed");
        if (ok) DeleteFileA(mark.c_str());
    }
    g_msgdialog_open_hook = on_dialog;
}
