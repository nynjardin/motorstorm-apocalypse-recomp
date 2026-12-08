/* MotorStorm: Apocalypse port -- portable mode: the exe at the root of the game folder.
 *
 *   <game>\PS3_GAME\...              the dump, read in place, never written
 *   <game>\MotorStormApocalypse.exe  this exe, started WITHOUT ARGUMENTS (double click, Launcher.exe)
 *   <game>\Launcher.exe               the launcher (launcher\, docs\lanceur.md)
 *   <game>\recomp\EBOOT.elf          the decrypted EBOOT (rpcs3.exe --decrypt PS3_GAME\USRDIR\EBOOT.BIN); in the
 *                                    PORT_V106 build (the one the player's folder holds since 2026-11-28) the EBOOT of
 *                                    the 1.06 update, and the update's data archives are required:
 *   <game>\recomp\dev_hdd0\game\BLES00000\USRDIR\ms3patchv0101..0106.psarc   (PORT_V106 build only)
 *   <game>\recomp\psarc_patches.bin, libsre_image.bin, dev_flash\   what port\run.bat points at
 *   <game>\recomp\dev_hdd0\, dev_hdd1\, shader_cache\   caches the game writes (useful to anyone: they go with it)
 *   <game>\Save\                     what concerns this player only, made again when missing, outside recomp\
 *                                    so that a copy of the game can leave it out: save and trophies
 *                                    (PS3_GAMEDATA_ROOT), settings.ini (NAME=value lines written by the
 *                                    launcher, optional), game_settings.ini (the same, written by the game's
 *                                    PC GRAPHICS screen until the launcher takes them in), lanceur.json,
 *                                    .lanceur-webview\, run.log, run.prev.log,
 *                                    Photos\ (the photo mode's pictures: PS3_VFS_REDIRECT)
 *
 * Every path is relative to the exe: the folder can be moved or copied to another PC as it is.
 * With arguments (port\run.bat: <ELF> <VFS root>) nothing here applies.
 *
 * The settings are environment variables, the port's and the toolkit's only interface. Order:
 * what the process environment already holds wins, then Save\game_settings.ini, then Save\settings.ini, then the defaults
 * below (the same as port\run.bat and port\run_lan.bat: keep the three in step). They are set in
 * an early static initializer (init_seg(lib)): some readers cache their variable in a static.
 *
 *   PORT_INSTANCE=<n>   n >= 2: another copy of the game on the same PC (LAN tests): its own save
 *                       (Save\save_p<n>), HDD (recomp\p<n>\), both copied from instance 1 the first
 *                       time, log (Save\run_p<n>.log), pad file and window title.
 *   PORT_LAN_LOCAL=<n>  with PORT_NET_LAN=1: n instances on this machine (1 = 2), instance k is
 *                       127.0.0.k and talks to all the others.
 */
#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS     /* freopen: see the log redirection */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <io.h>
#include <string>
#include <vector>

#pragma warning(disable : 4073)     /* initializers put in the library initialization area */
#pragma init_seg(lib)

namespace {

std::string g_elf;                  /* empty: not in portable mode */

bool env_has(const char* name)
{
    return std::getenv(name) != nullptr;    /* through getenv_cache.cpp, which follows _putenv_s (the CRT's own copy does not) */
}
void env_default(const char* name, const std::string& value)
{
    if (!env_has(name)) _putenv_s(name, value.c_str());
}
std::string env_get(const char* name)
{
    const char* v = std::getenv(name);
    return v ? v : "";
}

[[noreturn]] void fail(const wchar_t* text)
{
    MessageBoxW(nullptr, text, L"MotorStorm: Apocalypse", MB_OK | MB_ICONERROR);
    ExitProcess(2);
}

bool exists(const std::string& p)
{
    const DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES;
}

/* The address of the card of the default route (not the first address of the host name: on a PC
 * with VPN adapters that one was a VPN). No packet is sent: connect() on UDP only picks a route. */
std::string default_route_ip()
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return "";
    std::string out;
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s != INVALID_SOCKET) {
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(53);
        inet_pton(AF_INET, "8.8.8.8", &to.sin_addr);
        sockaddr_in me{};
        int len = sizeof me;
        if (!connect(s, (sockaddr*)&to, sizeof to) && !getsockname(s, (sockaddr*)&me, &len)) {
            char buf[32] = "";
            if (inet_ntop(AF_INET, &me.sin_addr, buf, sizeof buf)) out = buf;
        }
        closesocket(s);
    }
    WSACleanup();
    return out;
}

/* Moves to <game>\Save what older folders kept in recomp\ for this player only (the launcher does the same at
 * its start, launcher\src-tauri\src\main.rs move_user_files): the content of recomp\save (save, trophies),
 * save_p<n>\, run*.log, lanceur.json, settings.ini, .lanceur-webview\. One entry at a time, never over one
 * already in Save; a copy when the rename fails (the original then stays: nothing is deleted). */
void move_user_files(const std::string& data, const std::string& user)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(user, ec);
    const auto move = [](const fs::path& from, const fs::path& to) {
        std::error_code e;
        if (!fs::exists(from, e) || fs::exists(to, e)) return;
        fs::rename(from, to, e);
        if (e) fs::copy(from, to, fs::copy_options::recursive, e);
    };
    std::vector<fs::path> list;                     /* listed first: entries leave the folder being read */
    const fs::path old_save = fs::path(data) / "save";
    if (fs::is_directory(old_save, ec))
        for (const auto& e : fs::directory_iterator(old_save, ec)) list.push_back(e.path());
    for (const auto& e : fs::directory_iterator(data, ec)) {
        const std::string n = e.path().filename().string();
        const bool log = n.rfind("run", 0) == 0 && n.size() > 4 && n.compare(n.size() - 4, 4, ".log") == 0;
        if (log || n.rfind("save_p", 0) == 0 || n == "lanceur.json" || n == "settings.ini" || n == ".lanceur-webview")
            list.push_back(e.path());
    }
    for (const fs::path& p : list) move(p, fs::path(user) / p.filename());
    fs::remove(old_save, ec);                       /* only when empty */
    /* The photo mode's pictures: the title keeps them in its HDD folder (BLES00000 = the toolkit's
     * default title id), sent to Save\Photos since 2026-12-04 (PS3_VFS_REDIRECT, toolkit patch #101). */
    move(fs::path(data) / "dev_hdd0" / "game" / "BLES00000" / "USRDIR" / "Photos", fs::path(user) / "Photos");
}

void read_settings(const std::string& path)
{
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        env_default(line.substr(0, eq).c_str(), line.substr(eq + 1));
    }
}

struct Portable {
    Portable()
    {
        int argc = 0;
        if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) LocalFree(argv);
        if (argc >= 2) return;                      /* port\run.bat: <ELF> <VFS root> */

        char exe[MAX_PATH * 2] = "";
        GetModuleFileNameA(nullptr, exe, sizeof exe);
        std::string root(exe);
        root.erase(root.find_last_of("\\/"));
        const std::string data = root + "\\recomp";

        if (!exists(root + "\\PS3_GAME\\USRDIR\\ms3.psarc"))
            /* Both languages, English first: the launcher's language setting is not read yet. */
            fail(L"The game was not found.\n\nMotorStormApocalypse.exe must be at the root of the "
                 L"game folder, beside the PS3_GAME folder (MotorStorm: Apocalypse, BCES00484).\n\n"
                 L"————\n\n"
                 L"Le jeu est introuvable.\n\nMotorStormApocalypse.exe doit être posé à la racine du "
                 L"dossier du jeu, à côté du dossier PS3_GAME (MotorStorm: Apocalypse, BCES00484).");
        g_elf = data + "\\EBOOT.elf";
        if (!exists(g_elf))
            fail(L"recomp\\EBOOT.elf was not found.\n\nIt is the game's decrypted executable: "
                 L"rpcs3.exe --decrypt PS3_GAME\\USRDIR\\EBOOT.BIN, then copy the resulting file "
                 L"as recomp\\EBOOT.elf.\n\n"
                 L"————\n\n"
                 L"recomp\\EBOOT.elf est introuvable.\n\nC'est l'exécutable du jeu déchiffré : "
                 L"rpcs3.exe --decrypt PS3_GAME\\USRDIR\\EBOOT.BIN, puis copier le fichier obtenu "
                 L"sous le nom recomp\\EBOOT.elf.");
#ifdef PORT_V106
        /* The 1.06 update's data archives, where the title looks for them (the toolkit's default title id). The disc
         * build must NOT find them there (it loads for ever), the 1.06 build cannot start without them. */
        if (!exists(data + "\\dev_hdd0\\game\\BLES00000\\USRDIR\\ms3patchv0106.psarc"))
            fail(L"The 1.06 update's archives were not found.\n\nms3patchv0101.psarc ... ms3patchv0106.psarc must be in "
                 L"recomp\\dev_hdd0\\game\\BLES00000\\USRDIR (they come from the update's packages).\n\n"
                 L"————\n\n"
                 L"Les archives de la mise à jour 1.06 sont introuvables.\n\nms3patchv0101.psarc ... "
                 L"ms3patchv0106.psarc doivent être dans recomp\\dev_hdd0\\game\\BLES00000\\USRDIR "
                 L"(elles viennent des paquets de la mise à jour).");
#endif

        /* What concerns this player only and is made again when missing sits in <game>\Save beside the exe, out
         * of recomp\, so that a copy of the game can leave it out (user, 2026-12-04): the save and trophies, the
         * launcher's settings, the logs, the test instances' saves. Older folders kept them in recomp\: moved. */
        const std::string user = root + "\\Save";
        move_user_files(data, user);
        /* The values chosen in the game's own PC GRAPHICS screen (port/game_options.cpp) win over the launcher's
         * settings.ini: they are newer. The launcher takes them in and removes the file when it starts or when
         * the game ends, and passes its settings in the environment (which wins over both). A test instance
         * (PORT_INSTANCE >= 2) keeps its own beside its save. */
        {
            const int k = std::atoi(env_get("PORT_INSTANCE").c_str());
            const std::string own = k >= 2 ? user + "\\save_p" + std::to_string(k) + "\\game_settings.ini"
                                           : user + "\\game_settings.ini";
            env_default("PORT_GAME_SETTINGS", own);
            read_settings(env_get("PORT_GAME_SETTINGS"));
        }
        read_settings(user + "\\settings.ini");

        const int inst = std::atoi(env_get("PORT_INSTANCE").c_str());
        std::string hdd = data, save = user, log = user + "\\run.log";
        if (inst >= 2) {
            const std::string n = std::to_string(inst);
            hdd = data + "\\p" + n;                 /* a copy of the caches: stays with them in recomp\ */
            save = user + "\\save_p" + n;
            log = user + "\\run_p" + n + ".log";
            env_default("PS3_TITLE", "ps3recomp P" + n);
            env_default("PAD_FILE", env_get("TEMP") + "\\motorstorm_pad" + n + ".txt");
            std::error_code ec;                     /* first use: start from instance 1's save and cache */
            namespace fs = std::filesystem;
            if (!fs::exists(save, ec))
                for (const char* d : { "\\dev_hdd0", "\\trophies" })
                    if (fs::exists(user + d, ec)) fs::copy(user + d, save + d, fs::copy_options::recursive, ec);
            if (!fs::exists(hdd, ec)) {
                fs::create_directories(hdd, ec);
                for (const char* d : { "\\dev_hdd0", "\\dev_hdd1" })
                    if (fs::exists(data + d, ec)) fs::copy(data + d, hdd + d, fs::copy_options::recursive, ec);
            }
        }
        for (const std::string& d : { data + "\\shader_cache", hdd + "\\dev_hdd0", hdd + "\\dev_hdd1", save, save + "\\Photos" }) {
            std::error_code ec;
            std::filesystem::create_directories(d, ec);
        }

        /* Where things are. */
        env_default("PS3_VFS_ROOT", root);
        env_default("PS3_HDD0_ROOT", hdd + "\\dev_hdd0");
        env_default("PS3_HDD1_ROOT", hdd + "\\dev_hdd1");
        env_default("PS3_GAMEDATA_ROOT", save);
        /* The photo mode's pictures are the player's: in Save\Photos, not in the HDD cache (toolkit #101). */
        env_default("PS3_VFS_REDIRECT", "/dev_hdd0/game/BLES00000/USRDIR/Photos=" + save + "\\Photos");
        env_default("RSX_SHADER_CACHE", data + "\\shader_cache");
        env_default("PS3_DEV_FLASH", data + "\\dev_flash");
        /* A crash writes its own minidump there (port\crash_dump.cpp; the folder appears only then). Same in port\run.bat. */
        env_default("PORT_CRASH_DUMP", data + "\\crash");
        {
            /* PORT_QUALITY=max | min (the launcher's "distance quality"): the same patch list plus a profile of
             * /scripts/viewportquality.xml (port\psarc_quality_*.json, scripts\psarc_patch.py); anything else, or the
             * file missing = the list without a profile (the game's own settings). Same rule in port\run.bat. */
            std::string list = data + "\\psarc_patches.bin";
            const std::string q = env_get("PORT_QUALITY");
            if ((q == "max" || q == "min") && exists(data + "\\psarc_patches_q" + q + ".bin"))
                list = data + "\\psarc_patches_q" + q + ".bin";
            if (exists(list)) env_default("PORT_PSARC_PATCHES", list);
        }
        /* PORT_PAD_GLYPHS=xbox (the launcher's "button pictograms") reads this table: port\pad_glyphs.cpp. */
        if (exists(data + "\\pad_glyphs_xbox.bin")) env_default("PORT_PAD_GLYPHS_FILE", data + "\\pad_glyphs_xbox.bin");
#ifdef PORT_V106
        /* What port\run.bat sets for the 1.06 build: BootCheck must report the PATCH attribute or the update's archives
         * are never mounted (toolkit patch #75); the virtual camera makes the 1.06 boot stall (PlayStation Move / Eye code). */
        env_default("PS3_GAME_ATTRIBUTES", "1");
        env_default("PS3_CAMERA", "0");
#endif
        if (exists(data + "\\libsre_image.bin")) env_default("PORT_LIBSRE_IMAGE", data + "\\libsre_image.bin");

        /* The title's LAN mode (port\run_lan.bat, docs\reseau.md). */
        if (env_get("PORT_NET_LAN") == "1") {
            env_default("PS3_NET_ONLINE", "1");
            env_default("PSNR_SERVER", "127.0.0.1");
            env_default("PORT_NETCTL_TOOLKIT", "1");
            env_default("PS3_HTTP_BLOCK", "online.scee.com");
            env_default("PS3_NET_P2P_PORT", "3659");
            env_default("PORT_SIM_RT", "1");
            env_default("PORT_SIM_INTERVAL", "2");
            if (env_has("PORT_LAN_LOCAL")) {        /* = how many instances on this machine (1 = 2) */
                const int me = inst >= 2 ? inst : 1;
                int n = std::atoi(env_get("PORT_LAN_LOCAL").c_str());
                if (n < 2) n = 2;
                if (n > 16) n = 16;
                std::string peers;
                for (int k = 1; k <= n; k++)
                    if (k != me) peers += (peers.empty() ? "" : ",") + ("127.0.0." + std::to_string(k));
                env_default("PS3_NET_IP", "127.0.0." + std::to_string(me));
                env_default("PS3_NET_PEERS", peers);
                /* Each instance its own controller (toolkit patch #95, same rule as port\run_lan.bat): XInput
                 * slot me - 1, none beyond the four slots. The launcher sets PS3_PAD_SLOTS itself. */
                env_default("PS3_PAD_SLOTS", me <= 4 ? std::to_string(me - 1) : std::string("-"));
                /* Fewer controllers than games: the one there follows the active window (toolkit patch #96). */
                env_default("PS3_PAD_SHARED", n == 2 ? "0,1" : n == 3 ? "0,1,2" : "0,1,2,3");
            }
            if (!env_has("PS3_NET_IP")) {
                const std::string ip = default_route_ip();
                if (!ip.empty()) env_default("PS3_NET_IP", ip);
            }
        }

        /* The port's defaults (port\run.bat explains each). */
        /* A sixth SPU lane and three helper threads for the texture checksums (2026-12-08): only on a machine with
         * at least 12 logical processors (measured on 16; on fewer the game's own threads would share cores). */
        if (GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) >= 12) {
            env_default("SPURS_NSPUS", "6");
            env_default("SPURS_MAXCONT", "EvoDefault:6,EvoHigh:6");
            env_default("TEX_CSUM_THREADS", "3");
            env_default("GEO_PRE_THREADS", "3");      /* toolkit #142: the cached geometry's hashes checked by helper threads */
        }
        static const char* const kDefaults[][2] = {
            { "SPU_INTERP_UNLIFTED", "1" }, { "PORT_JOBMODS", "1" },
            { "SPURS_MAXCONT", "EvoDefault:5,EvoHigh:2" }, { "PORT_DXT_MEMO", "1" }, { "SPU_MFC_LOOKUP_CACHE", "1" },
            { "PORT_STALL_WATCH", "600" }, { "PORT_PRIORITY", "above" },
            { "PORT_FIFO_WAIT", "3" }, { "PORT_RJ_SPLIT", "200" }, { "RSX_ASYNC", "1" }, { "PS3_USLEEP_SPIN", "8" },
            { "PS3RECOMP_PPU_RESV_OPEN_COUNT", "1" }, { "PS3RECOMP_SPURS_WORKER_WAKE", "1" },
            { "SPU_FLOAT_RZ", "1" }, { "GEO_CACHE", "1" }, { "PORT_SIM_RT", "0" },
            { "GCM_SEMA_ACQUIRE", "1" }, { "GCM_SEMA_ACQUIRE_MS", "250" },
            { "RSX_MAX_VERTICES", "3145728" }, { "VP_NOFIXPROJ", "1" },
            { "PORT_PLAY_VIDEOS", "1" }, { "VDEC_SEQDONE_ASYNC_MS", "30" },
        };
        for (const auto& d : kDefaults) env_default(d[0], d[1]);
        /* The player's folder renders in Full HD unless told otherwise (the launcher's "picture resolution",
         * its DEFAULT_RES). NOT a default of port\run.bat: the development runs and their measurements stay
         * at the title's own 1280x720. */
        env_default("PORT_RES", "1920x1080");

        /* The log. Started by the launcher, stdout and stderr already ARE the log file (it opens
         * Save\run.log and hands it over, as run.bat's redirection does): nothing to do.
         * Started by a double click, they are a console made for us: the log is put under them
         * and that console window is hidden. (FreeConsole instead of hiding left the log EMPTY
         * for the whole run, 2026-11-24: do not detach.) The previous log is kept once. */
        const DWORD kind = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));
        if (kind == FILE_TYPE_DISK || kind == FILE_TYPE_PIPE) {
            std::printf("[portable] root %s, instance %d, name %s, address %s\n", root.c_str(),
                        inst >= 2 ? inst : 1, env_get("PS3_NP_ONLINE_ID").c_str(), env_get("PS3_NET_IP").c_str());
            return;
        }
        const std::string prev = log.substr(0, log.size() - 4) + ".prev.log";
        MoveFileExA(log.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
        /* Opened by Win32 with full sharing (freopen_s opens unshared: the log could not be read
         * while the game runs), then put under stdout and stderr. Started without a console,
         * the two streams have no descriptor yet: NUL gives them one first. */
        const HANDLE h = CreateFileA(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const int fd = h != INVALID_HANDLE_VALUE ? _open_osfhandle((intptr_t)h, _O_WRONLY | _O_TEXT) : -1;
        if (fd >= 0) {
            if (_fileno(stdout) < 0) (void)freopen("NUL", "w", stdout);
            if (_fileno(stderr) < 0) (void)freopen("NUL", "w", stderr);
            if (_fileno(stdout) >= 0) _dup2(fd, _fileno(stdout));
            if (_fileno(stderr) >= 0) _dup2(fd, _fileno(stderr));
        }
        DWORD owners[2];
        if (GetConsoleProcessList(owners, 2) == 1)                  /* a console made for us alone */
            if (const HWND con = GetConsoleWindow()) ShowWindow(con, SW_HIDE);
        std::printf("[portable] root %s, instance %d, name %s, address %s\n", root.c_str(),
                    inst >= 2 ? inst : 1, env_get("PS3_NP_ONLINE_ID").c_str(), env_get("PS3_NET_IP").c_str());
    }
};
Portable g_portable;

}   // namespace

/* The ELF to load when the exe was started without arguments, or nullptr. */
const char* port_portable_elf(void) { return g_elf.empty() ? nullptr : g_elf.c_str(); }

#else
const char* port_portable_elf(void) { return nullptr; }
#endif
