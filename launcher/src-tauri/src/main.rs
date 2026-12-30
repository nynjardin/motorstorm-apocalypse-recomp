//! MotorStorm: Apocalypse launcher -- a portable launcher for the PC port.
//!
//! It sits at the root of the game folder, beside MotorStormApocalypse.exe and PS3_GAME, and
//! writes nothing outside that folder: its settings (Save/lanceur.json), the web view's data
//! (Save/.lanceur-webview), what it hands to the game (Save/settings.ini) and the game's log
//! (Save/run.log). Save, beside the exe, holds what concerns this player only (the game's save
//! too): a copy of the game can leave it out; recomp holds the game's own files.
//!
//! The contract with the game (port/portable.cpp, docs/lanceur.md): the exe started without
//! arguments finds everything relative to itself; its settings are environment variables, taken
//! from its environment first, then from Save/settings.ini (NAME=value lines), then from its
//! own defaults. The launcher writes that file (so a double click on the exe plays with the
//! same settings) and passes the same variables to the game it starts.

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, HashMap};
use std::net::{ToSocketAddrs, UdpSocket};
use std::path::{Path, PathBuf};
use std::process::{Child, Command};
use std::sync::Mutex;
use tauri::{Emitter, Manager, State, WebviewUrl, WebviewWindowBuilder};

const GAME_EXE: &str = "MotorStormApocalypse.exe";
const DATA: &str = "recomp";
/// What concerns this player only, made again when missing (since 2026-12-04; recomp before).
const USER: &str = "Save";

/// Moves to Save what older folders kept in recomp for this player only (the game's exe does the
/// same, port/portable.cpp move_user_files): the content of recomp/save (save, trophies),
/// save_p<n>, run*.log, lanceur.json, settings.ini, .lanceur-webview. One entry at a time, never
/// over one already in Save; nothing is deleted (a rename that fails leaves the entry, the game's
/// exe then copies it). Only in a game folder (recomp there).
fn move_user_files(folder: &Path) {
    let (data, user) = (folder.join(DATA), folder.join(USER));
    if !data.is_dir() {
        return;
    }
    let _ = std::fs::create_dir_all(&user);
    let entries = |dir: &Path| -> Vec<PathBuf> {
        std::fs::read_dir(dir).map(|r| r.flatten().map(|e| e.path()).collect()).unwrap_or_default()
    };
    let old_save = data.join("save");
    let mut list = entries(&old_save);
    list.extend(entries(&data).into_iter().filter(|p| {
        let n = p.file_name().and_then(|n| n.to_str()).unwrap_or("");
        (n.starts_with("run") && n.ends_with(".log") && n.len() > 4)
            || n.starts_with("save_p")
            || matches!(n, "lanceur.json" | "settings.ini" | ".lanceur-webview")
    }));
    for from in list {
        let to = user.join(from.file_name().unwrap_or_default());
        if !to.exists() {
            let _ = std::fs::rename(&from, &to);
        }
    }
    let _ = std::fs::remove_dir(&old_save); // only when empty
}
const VERSION: &str = env!("CARGO_PKG_VERSION");
/// The last version that changed the GAME (its exe or what recomp holds). A release that only changes the launcher
/// leaves it as it is: nobody is asked to build the game again for nothing.
const GAME_SINCE: &str = "0.8.6";
/// The version the game in the folder was made from (scripts/deploy_game.ps1 writes it; absent before 0.8.6).
const GAME_VERSION_FILE: &str = "game_version.txt";
/// Where a newer version shows (the page compares VERSION with the latest published release, ui/app.js):
/// what "open" shows for "maj". Nothing is downloaded.
const UPDATE_PAGE: &str = "https://github.com/nynjardin/motorstorm-apocalypse-recomp/releases/latest";
/// The languages on the disc (BCES00484), as the codes PS3_LANG takes.
const GAME_LANGS: [&str; 14] = ["en", "fr", "de", "es", "it", "nl", "pt", "sv", "no", "da", "fi", "ko", "pl", "ru"];
/// The picture's size when the player chose none (the same default as port/portable.cpp).
const DEFAULT_RES: &str = "1920x1080";

#[derive(Clone, Serialize, Deserialize)]
#[serde(default)]
struct Settings {
    /// The launcher's language: "en" (default) or "fr".
    lang: String,
    /// The game's own language (PS3_LANG): "" = the one of Windows, or one of GAME_LANGS.
    game_lang: String,
    /// The player's name on the network: 3-16 letters, digits, '-' or '_'.
    pseudo: String,
    /// The title's LAN mode (multiplayer without a server).
    lan: bool,
    /// The network card's address; empty = the one of the default route.
    net_ip: String,
    /// Addresses that also get the LAN search (a network without broadcast: VPN), comma separated.
    peers: String,
    /// The frame-rate limit (the slider): "" = 30 FPS as on PS3; "60" = the title's real-time clock, one
    /// frame per vblank; "144" = that clock without the title's limiter, at most 144 frames a second
    /// (PORT_MAX_FPS); "max" = no limit but the screen's own refresh rate.
    fps: String,
    /// Before the slider (launchers before 0.7.0): "up to 60 FPS". Read from an old lanceur.json, moved into
    /// `fps` by `load`, never written again.
    #[serde(skip_serializing)]
    fps60: bool,
    /// The size the picture is rendered at, "<w>x<h>" (PORT_RES): Full HD by default, "1280x720" = as
    /// on a PS3. "" (a lanceur.json from before Full HD became the default) is read as the default.
    res: String,
    /// The game window: "" = the size of the picture, "<w>x<h>" (its inner size) or "fullscreen" (borderless).
    window: String,
    /// Distance quality (PORT_QUALITY): "" = the game's own settings, "max" or "min" (a profile of the
    /// game's viewportquality.xml: recomp/psarc_patches_q<name>.bin, docs/lanceur.md).
    quality: String,
    /// Picture options: anisotropic filtering (PORT_ANISO: "" = the game's own, "2", "4", "8", "16"),
    /// anti-aliasing of the scene (PORT_AA: "" = none, "fxaa", "smaa", "fsr" = AMD FSR temporal), render scale (PORT_SSAA: "" = 1,
    /// "1.5", "2": the scene computed that many times larger than the picture on each axis, supersampling;
    /// "0.75", "0.67", "0.5": smaller, enlarged again by AMD FSR 1.0), FSR sharpening (PORT_SHARPEN:
    /// "" = auto, on with FSR only; "off", "low", "medium", "high").
    aniso: String,
    aa: String,
    ssaa: String,
    /// Frame generation (PORT_FRAMEGEN), a frame made between two of the game's: "" = off, "on" = AMD FSR,
    /// "xess" = Intel XeSS.
    framegen: String,
    /// The game's motion blur (PORT_MOTION_BLUR): "" = on, as on the console; "off".
    motion_blur: String,
    /// HDR picture (PORT_HDR): "" = off, else the brightness of white in nits ("100" to "300").
    hdr: String,
    sharpen: String,
    /// The game's movies (logos, intro, Festival): false = PORT_PLAY_VIDEOS=0, a short clip instead.
    movies: bool,
    /// Button pictograms (PORT_PAD_GLYPHS): "" = auto (PlayStation when a Sony pad is plugged in, else Xbox),
    /// "ps" (the game's own), "xbox". Before 0.5.0, "" meant PlayStation.
    glyphs: String,
    /// The frames per second on the picture (PORT_FPS_COUNTER): "" = none, "tl" top left, "tr" top right.
    fps_counter: String,
    /// The controller this game reads: "" = all (the first is player 1), "1".."4" = that one only.
    pad: String,
    /// The steering wheel (PORT_WHEEL): "" = none, "auto" = the first one, "0EB7:0020" = that device.
    wheel: String,
    /// What the controller does beside the wheel (PORT_WHEEL_PAD): "" = helps it, same player; "2" = player 2.
    wheel_pad: String,
    /// Force feedback (PORT_WHEEL_FFB): the most the forces may reach, in percent of the wheel's own; 0 = off. Low by
    /// default: a direct drive wheel can hurt.
    wheel_force: u32,
    /// The wheel pushes the wrong way (PORT_WHEEL_FFB_INVERT).
    wheel_invert: bool,
    /// What the player assigned, per wheel: "0EB7:0020" -> control -> source (port/wheel_sdl.cpp). Only what differs
    /// from the wheel's defaults.
    wheel_maps: BTreeMap<String, BTreeMap<String, String>>,
    /// Two games on this PC (tests): each is its own loopback address.
    local_test: bool,
    /// The Dev section: the game's variables that are NOT at their default (NAME -> value). The
    /// page knows the list (DEV in ui/app.js); here they are passed on as they are.
    dev: BTreeMap<String, String>,
    /// Before the Dev section (launcher 0.1, 2026-11-25): read from an old lanceur.json, moved
    /// into `dev` by `load`, never written again.
    #[serde(skip_serializing)]
    rsx_async: bool,
    #[serde(skip_serializing)]
    spu_async_pool: bool,
    #[serde(skip_serializing)]
    geo_cache: bool,
    #[serde(skip_serializing)]
    game_log: bool,
    /// More NAME=value lines, as they are.
    extra: String,
    seconds: u64,
    sessions: u32,
}

impl Default for Settings {
    fn default() -> Self {
        let user: String = std::env::var("USERNAME")
            .unwrap_or_default()
            .chars()
            .filter(|c| c.is_ascii_alphanumeric() || *c == '-' || *c == '_')
            .take(16)
            .collect();
        Settings {
            lang: "en".into(),
            game_lang: String::new(),
            pseudo: if user.len() >= 3 { user } else { "Player".into() },
            lan: true,
            net_ip: String::new(),
            peers: String::new(),
            fps: String::new(),
            fps60: false,
            res: DEFAULT_RES.into(),
            window: String::new(),
            quality: String::new(),
            aniso: String::new(),
            aa: String::new(),
            ssaa: String::new(),
            framegen: String::new(),
            motion_blur: String::new(),
            hdr: String::new(),
            sharpen: String::new(),
            movies: true,
            glyphs: String::new(),
            fps_counter: String::new(),
            pad: String::new(),
            wheel: String::new(),
            wheel_pad: String::new(),
            wheel_force: 30,
            wheel_invert: false,
            wheel_maps: BTreeMap::new(),
            local_test: false,
            dev: BTreeMap::new(),
            rsx_async: true,
            spu_async_pool: true,
            geo_cache: true,
            game_log: false,
            extra: String::new(),
            seconds: 0,
            sessions: 0,
        }
    }
}

fn valid_pseudo(p: &str) -> bool {
    (3..=16).contains(&p.len()) && p.chars().all(|c| c.is_ascii_alphanumeric() || c == '-' || c == '_')
}

fn valid_variable_name(name: &str) -> bool {
    !name.is_empty() && name.len() <= 64 && name.chars().all(|c| c.is_ascii_alphanumeric() || c == '_')
}

fn valid_ips(list: &str) -> bool {
    list.split(',').map(str::trim).filter(|s| !s.is_empty()).all(|s| s.parse::<std::net::Ipv4Addr>().is_ok())
}

/// "0EB7:0020": a USB vendor and product.
fn valid_device(s: &str) -> bool {
    s.len() == 9 && s.bytes().enumerate().all(|(i, b)| if i == 4 { b == b':' } else { b.is_ascii_hexdigit() })
}

/// One of the two texts of a message: English unless the launcher is set to French.
fn tr<'a>(fr: bool, english: &'a str, french: &'a str) -> &'a str {
    if fr { french } else { english }
}

impl Settings {
    fn fr(&self) -> bool {
        self.lang == "fr"
    }

    fn load(folder: &Path) -> Settings {
        // In recomp when it could not be moved to Save (move_user_files).
        let mut s: Settings = std::fs::read_to_string(folder.join(USER).join("lanceur.json"))
            .or_else(|_| std::fs::read_to_string(folder.join(DATA).join("lanceur.json")))
            .ok()
            .and_then(|text| serde_json::from_str(text.trim_start_matches('\u{feff}')).ok())
            .unwrap_or_default();
        // The four boxes of the old "Troubleshooting" card become Dev settings.
        let mut old = |was_changed: bool, name: &str, value: &str| {
            if was_changed {
                s.dev.entry(name.to_string()).or_insert_with(|| value.to_string());
            }
        };
        old(!s.rsx_async, "RSX_ASYNC", "0");
        old(!s.spu_async_pool, "SPU_ASYNC_POOL", "0");
        old(!s.geo_cache, "GEO_CACHE", "0");
        old(s.game_log, "PORT_GAME_LOG", "1");
        (s.rsx_async, s.spu_async_pool, s.geo_cache, s.game_log) = (true, true, true, false);
        // The "up to 60 FPS" choice of launchers before 0.7.0 becomes the slider's 60.
        if s.fps60 && s.fps.is_empty() {
            s.fps = "60".into();
        }
        s.fps60 = false;
        // "" was 1280x720, the default until 2026-11-30: it cannot be told from a choice, and becomes
        // the new default (1280x720 is now written out when chosen).
        if s.res.is_empty() {
            s.res = DEFAULT_RES.into();
        }
        if s.take_game_settings(folder) {
            let _ = s.save(folder);
        }
        s
    }

    /// The values chosen in the game's own PC GRAPHICS screen (Options), written to Save/game_settings.ini
    /// by the game (port/game_options.cpp, NAME=value lines, only what differs from its launch): taken into
    /// these settings, then the file is removed (the game reads it before settings.ini while it is there).
    /// True when something was taken; the caller saves.
    fn take_game_settings(&mut self, folder: &Path) -> bool {
        let path = folder.join(USER).join("game_settings.ini");
        let Ok(text) = std::fs::read_to_string(&path) else { return false };
        let before = self.clone();
        // The game writes its "off" values out ("window", "1", "off", "0", "game"): here they are "".
        let off = |v: &str, offs: &[&str]| if offs.contains(&v) { String::new() } else { v.to_string() };
        for line in text.lines() {
            let line = line.trim();
            if line.is_empty() || line.starts_with('#') {
                continue;
            }
            let Some((name, value)) = line.split_once('=') else { continue };
            let value = value.trim();
            match name.trim() {
                "PORT_RES" => self.res = value.to_string(),
                "PORT_WINDOW" => self.window = off(value, &["window"]),
                "PORT_SSAA" => self.ssaa = off(value, &["1"]),
                "PORT_SHARPEN" => self.sharpen = off(value, &["auto"]),
                "PORT_AA" => self.aa = off(value, &["off"]),
                "PORT_FRAMEGEN" => self.framegen = off(value, &["off", "0"]),
                "PORT_MOTION_BLUR" => self.motion_blur = off(value, &["on", "1"]),
                "PORT_ANISO" => self.aniso = off(value, &["0"]),
                "PORT_QUALITY" => self.quality = off(value, &["game"]),
                "PORT_FPS_COUNTER" => self.fps_counter = off(value, &["off"]),
                "PORT_PAD_GLYPHS" => self.glyphs = off(value, &["auto"]),
                _ => {}
            }
        }
        let _ = std::fs::remove_file(&path);
        if self.check().is_err() {
            *self = before;
            return false;
        }
        true
    }

    fn save(&self, folder: &Path) -> Result<(), String> {
        let data = folder.join(USER);
        std::fs::create_dir_all(&data).map_err(|e| e.to_string())?;
        let text = serde_json::to_string_pretty(self).expect("settings as JSON");
        std::fs::write(data.join("lanceur.json"), text).map_err(|e| e.to_string())?;
        let mut ini = String::from(
            "# Written by Launcher.exe: change the settings in the launcher, this file is rewritten.\r\n\
             # NAME=value lines, read by MotorStormApocalypse.exe started without arguments.\r\n",
        );
        for (name, value) in self.variables(1) {
            ini.push_str(&format!("{name}={value}\r\n"));
        }
        std::fs::write(data.join("settings.ini"), ini).map_err(|e| e.to_string())
    }

    fn check(&self) -> Result<(), String> {
        let fr = self.fr();
        // The page marks the name field when the message starts with its label ("Player name" / "Pseudo").
        if !valid_pseudo(&self.pseudo) {
            return Err(tr(
                fr,
                "Player name: 3 to 16 characters, unaccented letters, digits, - or _.",
                "Pseudo : 3 à 16 caractères, lettres sans accent, chiffres, - ou _.",
            )
            .into());
        }
        if !valid_ips(&self.net_ip) || !valid_ips(&self.peers) {
            return Err(tr(fr, "Invalid network address (expected: a.b.c.d).", "Adresse réseau invalide (attendu : a.b.c.d).").into());
        }
        if !(self.game_lang.is_empty() || GAME_LANGS.contains(&self.game_lang.as_str())) {
            return Err(format!("{} {}", tr(fr, "Unexpected game language:", "Langue du jeu inattendue :"), self.game_lang));
        }
        let size_ok = |s: &str| {
            s.split_once('x').is_some_and(|(w, h)| {
                w.parse::<u32>().is_ok_and(|w| (320..=16384).contains(&w)) && h.parse::<u32>().is_ok_and(|h| (180..=16384).contains(&h))
            })
        };
        if !(self.res.is_empty() || size_ok(&self.res)) {
            return Err(format!("{} {}", tr(fr, "Unexpected resolution:", "Résolution inattendue :"), self.res));
        }
        if !(self.window.is_empty() || self.window == "fullscreen" || size_ok(&self.window)) {
            return Err(format!("{} {}", tr(fr, "Unexpected window size:", "Taille de fenêtre inattendue :"), self.window));
        }
        if !["", "1", "2", "3", "4", "s1", "s2", "s3", "s4"].contains(&self.pad.as_str()) {
            return Err(format!("{} {}", tr(fr, "Unexpected controller:", "Manette inattendue :"), self.pad));
        }
        let source_ok = |s: &str| s.len() <= 48 && s.chars().all(|c| c.is_ascii_alphanumeric() || matches!(c, ':' | '-' | '/'));
        if !(self.wheel.is_empty() || self.wheel == "auto" || valid_device(&self.wheel))
            || !["", "2"].contains(&self.wheel_pad.as_str())
            || self.wheel_force > 100
            || !self.wheel_maps.iter().all(|(device, map)| {
                valid_device(device) && map.iter().all(|(control, source)| valid_variable_name(control) && source_ok(source))
            })
        {
            return Err(tr(fr, "Unexpected steering wheel setting.", "Réglage de volant inattendu.").into());
        }
        if !["", "max", "min"].contains(&self.quality.as_str()) {
            return Err(format!("{} {}", tr(fr, "Unexpected distance quality:", "Qualité de distance inattendue :"), self.quality));
        }
        if !["", "2", "4", "8", "16"].contains(&self.aniso.as_str())
            || !["", "fxaa", "smaa", "fsr"].contains(&self.aa.as_str())
            || !["", "on", "xess"].contains(&self.framegen.as_str())
            || !["", "off"].contains(&self.motion_blur.as_str())
            || !["", "100", "150", "200", "250", "300"].contains(&self.hdr.as_str())
            || !["", "0.5", "0.67", "0.75", "1.5", "2"].contains(&self.ssaa.as_str())
            || !["", "off", "low", "medium", "high"].contains(&self.sharpen.as_str())
            || !["", "tl", "tr"].contains(&self.fps_counter.as_str())
            || !["", "60", "144", "max"].contains(&self.fps.as_str())
            || !["", "ps", "xbox"].contains(&self.glyphs.as_str())
        {
            return Err(tr(fr, "Unexpected picture option.", "Option d'image inattendue.").into());
        }
        for (name, value) in &self.dev {
            if !valid_variable_name(name) || value.len() > 1024 || value.contains(['\r', '\n']) {
                return Err(format!("{} {name}", tr(fr, "Unexpected Dev setting:", "Réglage Dev inattendu :")));
            }
        }
        Ok(())
    }

    /// What the game is told, for that instance (1 = the player's game, 2 = the second game
    /// of a test on one PC).
    fn variables(&self, instance: u32) -> Vec<(String, String)> {
        let mut v: Vec<(String, String)> = Vec::new();
        let mut set = |name: &str, value: &str| v.push((name.to_string(), value.to_string()));
        let pseudo = if instance >= 2 {
            let base: String = self.pseudo.chars().take(15).collect();
            format!("{base}{instance}")
        } else {
            self.pseudo.clone()
        };
        set("PS3_NP_ONLINE_ID", &pseudo);
        if !self.game_lang.is_empty() {
            set("PS3_LANG", &self.game_lang);
        }
        if self.lan {
            set("PORT_NET_LAN", "1");
            if self.local_test {
                set("PORT_LAN_LOCAL", "1");
            } else {
                if !self.net_ip.trim().is_empty() {
                    set("PS3_NET_IP", self.net_ip.trim());
                }
                if !self.peers.trim().is_empty() {
                    set("PS3_NET_PEERS", &self.peers.replace(' ', ""));
                }
            }
        }
        if instance >= 2 {
            set("PORT_INSTANCE", &instance.to_string());
        }
        // Above 30: the title's real-time clock (game speed follows the wall clock, docs/hle.md), one
        // frame per vblank. Above 60: the title's own limiter off (GCM_SEMA_ACQUIRE=0) and the port's
        // present limiter at 144 or off (PORT_MAX_FPS; the screen's refresh rate still applies).
        if !self.fps.is_empty() {
            set("PORT_SIM_RT", "1");
            set("PORT_SIM_INTERVAL", "1");
        }
        match self.fps.as_str() {
            "144" => {
                set("GCM_SEMA_ACQUIRE", "0");
                set("PORT_MAX_FPS", "144");
            }
            "max" => {
                set("GCM_SEMA_ACQUIRE", "0");
                set("PORT_MAX_FPS", "0");
            }
            _ => {}
        }
        if !self.res.is_empty() {
            set("PORT_RES", &self.res);
        }
        if !self.window.is_empty() {
            set("PORT_WINDOW", &self.window);
        }
        if !self.quality.is_empty() {
            set("PORT_QUALITY", &self.quality);
        }
        if !self.aniso.is_empty() {
            set("PORT_ANISO", &self.aniso);
        }
        if !self.aa.is_empty() {
            set("PORT_AA", &self.aa);
        }
        if !self.framegen.is_empty() {
            set("PORT_FRAMEGEN", &self.framegen);
        }
        if !self.motion_blur.is_empty() {
            set("PORT_MOTION_BLUR", &self.motion_blur);
        }
        if !self.hdr.is_empty() {
            set("PORT_HDR", &self.hdr);
        }
        if !self.ssaa.is_empty() {
            set("PORT_SSAA", &self.ssaa);
        }
        if !self.sharpen.is_empty() {
            set("PORT_SHARPEN", &self.sharpen);
        }
        if !self.movies {
            set("PORT_PLAY_VIDEOS", "0");
        }
        if !self.glyphs.is_empty() {
            set("PORT_PAD_GLYPHS", &self.glyphs);
        }
        if !self.fps_counter.is_empty() {
            set("PORT_FPS_COUNTER", &self.fps_counter);
        }
        // Which controller this game reads (PS3_PAD_SLOTS, XInput slots 0-3). "" = all of them, in
        // order (a second one is player 2 of the split screen). With two games on this PC each must
        // have its own: the first game takes the chosen one (the first by default), the second game
        // the next one.
        // "s1".."s4": a controller XInput does not see (PlayStation, Switch...), read through SDL
        // (PS3_PAD_SLOTS=s<n-1>, toolkit patch #158). With two games on this PC, the first game takes
        // it and the others take the Xbox-type controllers in order.
        let sdl = self
            .pad
            .strip_prefix('s')
            .and_then(|n| n.parse::<u32>().ok())
            .filter(|n| (1..=4).contains(n))
            .map(|n| n - 1);
        let chosen = self.pad.parse::<u32>().ok().filter(|n| (1..=4).contains(n)).map(|n| n - 1);
        if let Some(k) = sdl {
            if instance >= 2 {
                set("PS3_PAD_SLOTS", &((instance - 2) % 4).to_string());
            } else {
                set("PS3_PAD_SLOTS", &format!("s{k}"));
            }
        } else if self.lan && self.local_test {
            let first = chosen.unwrap_or(0);
            let slot = if instance >= 2 { (first + instance - 1) % 4 } else { first };
            set("PS3_PAD_SLOTS", &slot.to_string());
            // With one controller for the two games it follows the active window (PS3_PAD_SHARED).
            set("PS3_PAD_SHARED", &format!("{},{}", first, (first + 1) % 4));
        } else if let Some(slot) = chosen {
            set("PS3_PAD_SLOTS", &slot.to_string());
        }
        // The steering wheel: the first game only (one wheel, one player).
        if !self.wheel.is_empty() && instance < 2 {
            set("PORT_WHEEL", &self.wheel);
            if !self.wheel_pad.is_empty() {
                set("PORT_WHEEL_PAD", &self.wheel_pad);
            }
            set("PORT_WHEEL_FFB", &self.wheel_force.to_string());
            if self.wheel_invert {
                set("PORT_WHEEL_FFB_INVERT", "1");
            }
            for (device, map) in &self.wheel_maps {
                let list: Vec<String> = map.iter().map(|(control, source)| format!("{control}={source}")).collect();
                if !list.is_empty() {
                    set(&format!("PORT_WHEEL_MAP_{}", device.replace(':', "_")), &list.join(";"));
                }
            }
        }
        for (name, value) in &self.dev {
            if valid_variable_name(name) {
                set(name, value);
            }
        }
        for line in self.extra.lines() {
            let line = line.trim();
            if line.is_empty() || line.starts_with('#') {
                continue;
            }
            if let Some((name, value)) = line.split_once('=') {
                let name = name.trim();
                if valid_variable_name(name) {
                    set(name, value.trim());
                }
            }
        }
        // One line per variable, the last one set wins (the free lines over the Dev settings).
        let mut out: Vec<(String, String)> = Vec::new();
        for (name, value) in v.into_iter().rev() {
            if !out.iter().any(|(n, _)| n.eq_ignore_ascii_case(&name)) {
                out.push((name, value));
            }
        }
        out.reverse();
        out
    }
}

struct Launcher {
    folder: PathBuf,
    settings: Mutex<Settings>,
    /// Instance -> its running game, started from here.
    games: Mutex<HashMap<u32, Child>>,
    /// The game's `--wheel-watch` while the steering wheel page is shown.
    watch: Mutex<Option<Child>>,
    install: Mutex<Install>,
}

/// A Windows job: everything the installation starts belongs to it from its creation, so that one call ends it all.
/// (taskkill /T lists the processes first, then ends them: an RPCS3 created in between stayed.)
#[cfg(windows)]
mod job {
    use std::{ffi::c_void, os::windows::io::AsRawHandle, process::Child, ptr::null};

    #[link(name = "kernel32")]
    extern "system" {
        fn CreateJobObjectW(attributes: *const c_void, name: *const u16) -> *mut c_void;
        fn AssignProcessToJobObject(job: *mut c_void, process: *mut c_void) -> i32;
        fn TerminateJobObject(job: *mut c_void, code: u32) -> i32;
        fn CloseHandle(handle: *mut c_void) -> i32;
    }

    pub struct Job(*mut c_void);
    // A kernel handle: any thread may use it.
    unsafe impl Send for Job {}

    impl Job {
        /// None: Windows refused (the caller has taskkill left).
        pub fn of(child: &Child) -> Option<Job> {
            let handle = unsafe { CreateJobObjectW(null(), null()) };
            if handle.is_null() {
                return None;
            }
            let job = Job(handle);
            (unsafe { AssignProcessToJobObject(job.0, child.as_raw_handle() as *mut c_void) } != 0).then_some(job)
        }
        pub fn end(&self) -> bool {
            unsafe { TerminateJobObject(self.0, 1) != 0 }
        }
    }
    impl Drop for Job {
        fn drop(&mut self) {
            unsafe { CloseHandle(self.0) };
        }
    }
}

/// The installation of the game: install_game.ps1, beside the launcher (scripts/install_game.ps1 of the repository; a file
/// of its own, so that anyone can read what it does). It says where it is with "@..." lines.
#[derive(Default)]
struct Install {
    child: Option<Child>,
    #[cfg(windows)]
    job: Option<job::Job>,
    stopped: bool,
    state: InstallState,
}

#[derive(Clone, Default, Serialize)]
struct InstallState {
    running: bool,
    /// 1..count, its key ("check", "download"...) and how far it is, 0-100.
    step: u32,
    count: u32,
    key: String,
    percent: u32,
    done: bool,
    /// What went wrong: a key the page has a text for, and a detail (a path, a message).
    error: String,
    detail: String,
}
const INSTALL_SCRIPT: &str = "install_game.ps1";

#[derive(Serialize)]
struct Check {
    ok: bool,
    /// A missing optional piece does not prevent playing.
    needed: bool,
    name: &'static str,
    detail: String,
}

#[derive(Serialize)]
struct LauncherState {
    folder: String,
    launcher_version: String,
    /// The version the game was made from ("" = before 0.8.6), and whether a newer one changed the game since.
    game_version: String,
    game_old: bool,
    /// The copy of the disc lacks update packages (PS3_GAME\INSDIR): the installation offers other ways to get them.
    update_missing: bool,
    /// The size of the screen the launcher is on, "<w>x<h>" in real pixels ("" when unknown): offered
    /// in the list of picture resolutions.
    screen: String,
    checks: Vec<Check>,
    playable: bool,
    settings: Settings,
    /// This PC's IPv4 addresses; default_ip is the one of the default route.
    addresses: Vec<String>,
    default_ip: String,
    running: Vec<u32>,
}

/// A controller plugged in, as the game reads it (the game's `--list-pads`, toolkit patch #158).
#[derive(Clone, Serialize)]
struct Pad {
    /// The value of the "pad" setting that picks it: "1".."4" (XInput slot + 1), "s1".."s4" (the
    /// controllers XInput does not see, read through SDL, in the order the game numbers them).
    id: String,
    /// "xinput" or "sdl".
    kind: &'static str,
    /// As SDL names it ("Xbox One Controller", "PS5 Controller"...); may be empty.
    name: String,
}

/// Asks the game which controllers are plugged in: `MotorStormApocalypse.exe --list-pads` (no window,
/// nothing of the game started, ~0.3 s; seconds the first time Windows reads the exe), one line each
/// "pad<TAB>x|s<TAB><slot><TAB><name>".
fn list_pads(folder: &Path, wheel: &str) -> Result<Vec<Pad>, String> {
    let mut command = Command::new(folder.join(GAME_EXE));
    // PORT_WHEEL: a device the game takes as the wheel is not in the list, nor in its numbering.
    command.arg("--list-pads").env("PORT_WHEEL", wheel).current_dir(folder).stdin(std::process::Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let out = command.output().map_err(|e| format!("{GAME_EXE} : {e}"))?;
    let text = String::from_utf8_lossy(&out.stdout);
    let mut pads = Vec::new();
    for line in text.lines() {
        let f: Vec<&str> = line.trim_end_matches('\r').split('\t').collect();
        if f.len() < 3 || f[0] != "pad" {
            continue;
        }
        let Ok(slot) = f[2].parse::<u32>() else { continue };
        if slot > 3 {
            continue;
        }
        let name = f.get(3).map(|s| s.trim().to_string()).unwrap_or_default();
        match f[1] {
            "x" => pads.push(Pad { id: (slot + 1).to_string(), kind: "xinput", name }),
            "s" => pads.push(Pad { id: format!("s{}", slot + 1), kind: "sdl", name }),
            _ => {}
        }
    }
    Ok(pads)
}

#[derive(Clone, Serialize)]
struct SessionEnd {
    instance: u32,
    seconds: u64,
    code: Option<i32>,
}

/// The address of the card of the default route. Nothing is sent: connecting a UDP socket
/// only picks a route.
fn default_ip() -> String {
    UdpSocket::bind("0.0.0.0:0")
        .and_then(|s| s.connect("8.8.8.8:53").and_then(|_| s.local_addr()))
        .map(|a| a.ip().to_string())
        .unwrap_or_default()
}

fn addresses() -> Vec<String> {
    let mut out: Vec<String> = Vec::new();
    if let Ok(name) = std::env::var("COMPUTERNAME") {
        if let Ok(list) = (name.as_str(), 0u16).to_socket_addrs() {
            for a in list {
                if a.is_ipv4() && !a.ip().is_loopback() {
                    let ip = a.ip().to_string();
                    if !out.contains(&ip) {
                        out.push(ip);
                    }
                }
            }
        }
    }
    let d = default_ip();
    if !d.is_empty() && !out.contains(&d) {
        out.insert(0, d);
    }
    out
}

fn checks(folder: &Path, fr: bool) -> Vec<Check> {
    let data = folder.join(DATA);
    let has = |p: PathBuf| p.exists();
    let mut list = Vec::new();
    let mut add = |ok: bool, needed: bool, name: &'static str, missing: &str| {
        list.push(Check { ok, needed, name, detail: if ok { String::new() } else { missing.to_string() } })
    };
    add(
        has(folder.join("PS3_GAME").join("USRDIR").join("ms3.psarc")),
        true,
        tr(fr, "The game (PS3_GAME)", "Le jeu (PS3_GAME)"),
        tr(
            fr,
            "The launcher must be at the root of the game folder, beside PS3_GAME.",
            "Le lanceur doit être à la racine du dossier du jeu, à côté de PS3_GAME.",
        ),
    );
    add(has(folder.join(GAME_EXE)), true, GAME_EXE, tr(fr, "The installation above builds it.", "L'installation ci-dessus le fabrique."));
    add(
        has(data.join("EBOOT.elf")),
        true,
        "recomp\\EBOOT.elf",
        tr(
            fr,
            "The decrypted executable of the game's 1.06 update: the installation above puts it here.",
            "L'exécutable déchiffré de la mise à jour 1.06 du jeu : l'installation ci-dessus le met ici.",
        ),
    );
    // The update's six data archives, where the title looks for them (port/portable.cpp checks the last one).
    let usrdir = data.join("dev_hdd0").join("game").join("BLES00000").join("USRDIR");
    add(
        (1..=6).all(|n| has(usrdir.join(format!("ms3patchv010{n}.psarc")))),
        true,
        "recomp\\dev_hdd0\\game\\BLES00000\\USRDIR\\ms3patchv0101..0106.psarc",
        tr(
            fr,
            "The six data archives of the 1.06 update, without which the game does not start: the installation above puts them here.",
            "Les six archives de données de la mise à jour 1.06, sans lesquelles le jeu ne démarre pas : l'installation ci-dessus les met ici.",
        ),
    );
    add(
        has(data.join("psarc_patches.bin")),
        false,
        "recomp\\psarc_patches.bin",
        tr(
            fr,
            "Without it: the game search stays greyed out, and a network race ends back at the menu.",
            "Sans lui : « Trouver une partie » reste grisé, retour au menu après une course en réseau.",
        ),
    );
    add(
        has(data.join("dev_flash")),
        false,
        "recomp\\dev_flash",
        tr(
            fr,
            "Firmware files (RPCS3's dev_flash): without them, no MP3 music.",
            "Fichiers du firmware (dev_flash de RPCS3) : sans eux, pas de musique MP3.",
        ),
    );
    add(has(data.join("libsre_image.bin")), false, "recomp\\libsre_image.bin", tr(fr, "Optional.", "Optionnel."));
    list
}

fn version_numbers(v: &str) -> Vec<u32> {
    v.split('.').map(|n| n.parse().unwrap_or(0)).collect()
}
fn game_version(folder: &Path) -> String {
    let text = std::fs::read_to_string(folder.join(DATA).join(GAME_VERSION_FILE)).unwrap_or_default();
    let v = text.trim_start_matches('\u{feff}').trim();
    let plain = v.split('.').count() == 3 && v.split('.').all(|n| n.parse::<u32>().is_ok());
    if plain { v.to_string() } else { String::new() }
}

#[tauri::command]
fn state(window: tauri::WebviewWindow, launcher: State<Launcher>) -> LauncherState {
    let screen = window
        .current_monitor()
        .ok()
        .flatten()
        .or_else(|| window.primary_monitor().ok().flatten())
        .map(|m| format!("{}x{}", m.size().width, m.size().height))
        .unwrap_or_default();
    let checks = checks(&launcher.folder, launcher.settings.lock().unwrap().fr());
    let mut running: Vec<u32> = launcher.games.lock().unwrap().keys().copied().collect();
    running.sort();
    let game_version = game_version(&launcher.folder);
    LauncherState {
        game_old: launcher.folder.join(GAME_EXE).exists() && version_numbers(&game_version) < version_numbers(GAME_SINCE),
        game_version,
        update_missing: !(0..6).all(|n| launcher.folder.join("PS3_GAME").join("INSDIR").join(format!("DATA00{n}.PKG")).exists()),
        playable: checks.iter().all(|c| c.ok || !c.needed),
        checks,
        folder: launcher.folder.display().to_string(),
        // LAUNCHER_VERSION_AS=<x.y.z>: pretend to be that version (to see the update notice).
        launcher_version: std::env::var("LAUNCHER_VERSION_AS").unwrap_or_else(|_| VERSION.to_string()),
        screen,
        settings: launcher.settings.lock().unwrap().clone(),
        addresses: addresses(),
        default_ip: default_ip(),
        running,
    }
}

/// Keeps the page's settings (the play time stays the launcher's).
#[tauri::command]
fn save(launcher: State<Launcher>, settings: Settings) -> Result<(), String> {
    settings.check()?;
    let mut current = launcher.settings.lock().unwrap();
    let (seconds, sessions) = (current.seconds, current.sessions);
    *current = Settings { seconds, sessions, ..settings };
    if launcher.folder.join(DATA).exists() {
        current.save(&launcher.folder)?;
    }
    Ok(())
}

/// Starts the game (instance 1) or the second game of a test on this PC (instance 2). When it
/// ends, a "partie" event tells the page.
#[tauri::command]
fn play(app: tauri::AppHandle, launcher: State<Launcher>, instance: u32) -> Result<(), String> {
    let settings = {
        let mut current = launcher.settings.lock().unwrap();
        current.take_game_settings(&launcher.folder);   // saved below
        current.clone()
    };
    let fr = settings.fr();
    if let Some(c) = checks(&launcher.folder, fr).iter().find(|c| c.needed && !c.ok) {
        return Err(format!("{}{} {}", c.name, tr(fr, ":", " :"), c.detail));
    }
    settings.check()?;
    if instance >= 2 && !(settings.lan && settings.local_test) {
        return Err(tr(
            fr,
            "The second game is for the two-player test on this PC (tick it in the Dev section).",
            "Le deuxième jeu sert au test à deux sur ce PC (à cocher dans la section Dev).",
        )
        .into());
    }
    if launcher.games.lock().unwrap().contains_key(&instance) {
        return Err(tr(fr, "This game is already running.", "Ce jeu tourne déjà.").into());
    }
    settings.save(&launcher.folder)?;
    end_watch(&mut launcher.watch.lock().unwrap()); // the wheel is the game's now
    // The game's log: its stdout and stderr, as port\run.bat's redirection. Opened here (shared:
    // it can be read while the game runs) and handed over; the previous one is kept once.
    let data = launcher.folder.join(USER);
    std::fs::create_dir_all(&data).map_err(|e| e.to_string())?;
    let stem = if instance >= 2 { format!("run_p{instance}") } else { "run".to_string() };
    let log_path = data.join(format!("{stem}.log"));
    let _ = std::fs::rename(&log_path, data.join(format!("{stem}.prev.log")));
    let log = std::fs::File::create(&log_path).map_err(|e| format!("{} : {e}", log_path.display()))?;
    let log_err = log.try_clone().map_err(|e| e.to_string())?;
    let mut command = Command::new(launcher.folder.join(GAME_EXE));
    command
        .current_dir(&launcher.folder)
        .envs(settings.variables(instance))
        .stdin(std::process::Stdio::null())
        .stdout(log)
        .stderr(log_err);
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW: the game logs to Save\run.log
    }
    let child = command.spawn().map_err(|e| format!("{GAME_EXE} : {e}"))?;
    launcher.games.lock().unwrap().insert(instance, child);
    std::thread::spawn(move || {
        let clock = std::time::Instant::now();
        let launcher = app.state::<Launcher>();
        let code = loop {
            std::thread::sleep(std::time::Duration::from_millis(500));
            let mut games = launcher.games.lock().unwrap();
            let Some(child) = games.get_mut(&instance) else { break None };
            match child.try_wait() {
                Ok(None) => continue,
                Ok(Some(status)) => {
                    games.remove(&instance);
                    break status.code();
                }
                Err(_) => {
                    games.remove(&instance);
                    break None;
                }
            }
        };
        let seconds = clock.elapsed().as_secs();
        if instance == 1 {
            let mut settings = launcher.settings.lock().unwrap();
            settings.seconds += seconds;
            settings.sessions += 1;
            settings.take_game_settings(&launcher.folder);   // chosen in the game's PC GRAPHICS screen
            let _ = settings.save(&launcher.folder);
        }
        let _ = app.emit("partie", SessionEnd { instance, seconds, code });
    });
    Ok(())
}

/// The controllers plugged in (for the "Controller" list). Not while a game started from here runs: the
/// listing opens the controllers too (SDL sets a PlayStation pad's light), the page keeps its last list.
#[tauri::command]
async fn pads(app: tauri::AppHandle) -> Result<Vec<Pad>, String> {
    let launcher = app.state::<Launcher>();
    if !launcher.games.lock().unwrap().is_empty() {
        return Err("running".into());
    }
    let folder = launcher.folder.clone();
    let wheel = launcher.settings.lock().unwrap().wheel.clone();
    tauri::async_runtime::spawn_blocking(move || list_pads(&folder, &wheel)).await.map_err(|e| e.to_string())?
}

/// Starts reading the wheels and pedals for the steering wheel page: each line of the game's `--wheel-watch`
/// (port/wheel_sdl.cpp) becomes a "wheel" event. It ends with `wheel_unwatch`, with a game's start, or with the
/// launcher (its stdin closes).
#[tauri::command]
fn wheel_watch(app: tauri::AppHandle, launcher: State<Launcher>) -> Result<(), String> {
    if !launcher.games.lock().unwrap().is_empty() {
        return Err("running".into());
    }
    let mut watch = launcher.watch.lock().unwrap();
    end_watch(&mut watch);
    let mut command = Command::new(launcher.folder.join(GAME_EXE));
    command
        .arg("--wheel-watch")
        .current_dir(&launcher.folder)
        .stdin(std::process::Stdio::piped())
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let mut child = command.spawn().map_err(|e| format!("{GAME_EXE} : {e}"))?;
    let out = child.stdout.take();
    *watch = Some(child);
    std::thread::spawn(move || {
        use std::io::BufRead;
        let Some(out) = out else { return };
        for line in std::io::BufReader::new(out).split(b'\n') {
            let Ok(line) = line else { break };
            let _ = app.emit("wheel", String::from_utf8_lossy(&line).trim_end().to_string());
        }
    });
    Ok(())
}

fn end_watch(watch: &mut Option<Child>) {
    if let Some(mut child) = watch.take() {
        let _ = child.kill();
        let _ = child.wait();
    }
}

/// A short push of the wheel to the left, at that force (wheel_haptic.cpp keeps it mild): the player sees that force
/// feedback works, and which way it goes. The answer is a "push" line.
#[tauri::command]
fn wheel_push(launcher: State<Launcher>, device: String, percent: u32, invert: bool) -> Result<(), String> {
    use std::io::Write;
    if !valid_device(&device) {
        return Err("device".into());
    }
    let mut watch = launcher.watch.lock().unwrap();
    let input = watch.as_mut().and_then(|c| c.stdin.as_mut()).ok_or("not watching")?;
    writeln!(input, "push {device} {percent} {}", invert as u8).and_then(|_| input.flush()).map_err(|e| e.to_string())
}

#[tauri::command]
fn wheel_unwatch(launcher: State<Launcher>) {
    end_watch(&mut launcher.watch.lock().unwrap());
}

/// Stops a game started from here (a frozen game: nothing else of the PC is touched).
#[tauri::command]
fn stop(launcher: State<Launcher>, instance: u32) -> Result<(), String> {
    match launcher.games.lock().unwrap().get_mut(&instance) {
        Some(child) => child.kill().map_err(|e| e.to_string()),
        None => Ok(()),
    }
}

/// The game's own picture (PS3_GAME\ICON0.PNG, 320x176): read from the game folder, never
/// carried in the launcher's sources.
fn game_png(folder: &Path) -> Option<Vec<u8>> {
    std::fs::read(folder.join("PS3_GAME").join("ICON0.PNG")).ok()
}

/// The page's logo: ICON0.PNG as it is (raw bytes, an ArrayBuffer on the page's side).
#[tauri::command]
fn game_picture(launcher: State<Launcher>) -> Result<tauri::ipc::Response, String> {
    game_png(&launcher.folder).map(tauri::ipc::Response::new).ok_or_else(|| "no ICON0.PNG".into())
}

/// The page's background: the game's own PS3_GAME\PIC1.PNG (1920x1080), read from the game folder.
#[tauri::command]
fn game_background(launcher: State<Launcher>) -> Result<tauri::ipc::Response, String> {
    std::fs::read(launcher.folder.join("PS3_GAME").join("PIC1.PNG"))
        .map(tauri::ipc::Response::new)
        .map_err(|_| "no PIC1.PNG".into())
}

/// The window's icon: ICON0.PNG's emblem (its opaque pixels) in the smallest square around it,
/// as scripts\make_game_icon.ps1 makes the exes' icons. None without the file.
fn window_icon(folder: &Path) -> Option<tauri::image::Image<'static>> {
    let image = tauri::image::Image::from_bytes(&game_png(folder)?).ok()?;
    let (w, h, rgba) = (image.width() as usize, image.height() as usize, image.rgba());
    let (mut x0, mut y0, mut x1, mut y1) = (w, h, 0usize, 0usize);
    let mut any = false;
    for y in 0..h {
        for x in 0..w {
            if rgba[(y * w + x) * 4 + 3] > 8 {
                any = true;
                (x0, y0, x1, y1) = (x0.min(x), y0.min(y), x1.max(x), y1.max(y));
            }
        }
    }
    if !any {
        return None;
    }
    let side = (x1 - x0 + 1).max(y1 - y0 + 1);
    // The square's corner in the picture (may be outside it: those pixels stay transparent).
    let left = (x0 + x1 + 1) as isize / 2 - side as isize / 2;
    let top = (y0 + y1 + 1) as isize / 2 - side as isize / 2;
    let mut out = vec![0u8; side * side * 4];
    for y in 0..side {
        for x in 0..side {
            let (sx, sy) = (left + x as isize, top + y as isize);
            if sx >= 0 && sy >= 0 && (sx as usize) < w && (sy as usize) < h {
                let s = (sy as usize * w + sx as usize) * 4;
                out[(y * side + x) * 4..][..4].copy_from_slice(&rgba[s..s + 4]);
            }
        }
    }
    Some(tauri::image::Image::new_owned(out, side as u32, side as u32))
}

/// Shows a place of the game folder: "dossier", "sauvegarde", "journal"; "maj": the repository's page.
#[tauri::command]
fn install_state(launcher: State<Launcher>) -> InstallState {
    launcher.install.lock().unwrap().state.clone()
}

/// A file or folder chosen by the player: "firmware" (PS3UPDAT.PUP) or "folder" (where the build goes, the update packages).
#[tauri::command]
async fn install_pick(what: String) -> Option<String> {
    let picked = if what == "firmware" {
        rfd::AsyncFileDialog::new().add_filter("PS3UPDAT.PUP", &["pup"]).pick_file().await
    } else {
        rfd::AsyncFileDialog::new().pick_folder().await
    };
    picked.map(|f| f.path().display().to_string())
}

/// Starts the installation in this folder. Each change of its state is an "install" event.
#[tauri::command]
fn install_start(
    app: tauri::AppHandle,
    launcher: State<Launcher>,
    firmware: String,
    work: String,
    updates: String,
    download: bool,
    tools: bool,
) -> Result<(), String> {
    use std::io::BufRead;
    if !launcher.games.lock().unwrap().is_empty() {
        return Err(tr(launcher.settings.lock().unwrap().fr(), "Close the game first.", "Fermez d'abord le jeu.").into());
    }
    let mut install = launcher.install.lock().unwrap();
    if install.state.running {
        return Ok(());
    }
    end_watch(&mut launcher.watch.lock().unwrap()); // it holds the game's exe
    let script = launcher.folder.join(INSTALL_SCRIPT);
    if !script.is_file() {
        return Err(tr(
            launcher.settings.lock().unwrap().fr(),
            "install_game.ps1 is missing: extract it from the downloaded zip, beside Launcher.exe.",
            "Il manque install_game.ps1 : extrayez-le du zip téléchargé, à côté de Launcher.exe.",
        )
        .into());
    }
    let mut command = Command::new("powershell.exe");
    command.args(["-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File"]).arg(&script);
    command.arg("-GameDir").arg(&launcher.folder).args(["-Version", VERSION]);
    for (name, value) in [("-Firmware", &firmware), ("-WorkDir", &work), ("-UpdateDir", &updates)] {
        if !value.trim().is_empty() {
            command.arg(name).arg(value.trim());
        }
    }
    if tools {
        command.arg("-InstallTools");
    }
    if download {
        command.arg("-DownloadUpdate");
    }
    // LAUNCHER_INSTALL_SOURCE=<zip>: the sources of a version that is not published yet (tests).
    if let Ok(source) = std::env::var("LAUNCHER_INSTALL_SOURCE") {
        command.arg("-Source").arg(source);
    }
    command.stdin(std::process::Stdio::null()).stdout(std::process::Stdio::piped()).stderr(std::process::Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let mut child = command.spawn().map_err(|e| format!("powershell.exe : {e}"))?;
    let out = child.stdout.take();
    // At once: PowerShell is still starting, it has no child yet.
    #[cfg(windows)]
    let job = job::Job::of(&child);
    *install = Install { child: Some(child), #[cfg(windows)] job, stopped: false, state: InstallState { running: true, ..Default::default() } };
    drop(install);
    std::thread::spawn(move || {
        let launcher = app.state::<Launcher>();
        if let Some(out) = out {
            for line in std::io::BufReader::new(out).split(b'\n') {
                let Ok(line) = line else { break };
                let line = String::from_utf8_lossy(&line).trim_end().to_string();
                let mut words = line.splitn(3, ' ');
                let (kind, first, rest) = (words.next().unwrap_or(""), words.next().unwrap_or(""), words.next().unwrap_or(""));
                let mut install = launcher.install.lock().unwrap();
                let state = &mut install.state;
                match kind {
                    "@step" => {
                        let (count, key) = rest.split_once(' ').unwrap_or((rest, ""));
                        state.step = first.parse().unwrap_or(0);
                        state.count = count.parse().unwrap_or(0);
                        state.key = key.to_string();
                        state.percent = 0;
                    }
                    "@progress" => state.percent = first.parse().unwrap_or(0),
                    "@error" => {
                        state.error = first.to_string();
                        state.detail = rest.to_string();
                    }
                    "@done" => state.done = true,
                    _ => continue,
                }
                let state = state.clone();
                drop(install);
                let _ = app.emit("install", state);
            }
        }
        let mut install = launcher.install.lock().unwrap();
        if let Some(mut child) = install.child.take() {
            let _ = child.wait();
        }
        let stopped = install.stopped;
        let state = &mut install.state;
        state.running = false;
        if !state.done && (stopped || state.error.is_empty()) {
            state.error = if stopped { "stopped" } else { "unexpected" }.to_string();
            state.detail.clear();
        }
        let state = state.clone();
        drop(install);
        let _ = app.emit("install", state);
    });
    Ok(())
}

/// Stops the installation and what it started (compilers, RPCS3); started again, it goes on from the last finished step.
fn end_install(launcher: &Launcher) {
    let mut install = launcher.install.lock().unwrap();
    let Some(id) = install.child.as_ref().map(|c| c.id()) else { return };
    install.stopped = true;
    #[cfg(windows)]
    if install.job.as_ref().is_some_and(|j| j.end()) {
        return;
    }
    drop(install);
    let mut command = Command::new("taskkill.exe");
    command.args(["/T", "/F", "/PID", &id.to_string()]);
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let _ = command.status();
}

#[tauri::command]
async fn install_stop(app: tauri::AppHandle) {
    let _ = tauri::async_runtime::spawn_blocking(move || end_install(&app.state::<Launcher>())).await;
}

#[tauri::command]
fn open(launcher: State<Launcher>, what: String) -> Result<(), String> {
    let user = launcher.folder.join(USER);
    let fr = launcher.settings.lock().unwrap().fr();
    let (program, path) = match what.as_str() {
        "dossier" => ("explorer", launcher.folder.clone()),
        "sauvegarde" => {
            std::fs::create_dir_all(&user).map_err(|e| e.to_string())?;
            ("explorer", user)
        }
        "journal" => {
            let log = user.join("run.log");
            if !log.exists() {
                return Err(tr(
                    fr,
                    "No log yet: the game has not been started from here.",
                    "Pas encore de journal : le jeu n'a pas été lancé d'ici.",
                )
                .into());
            }
            ("notepad", log)
        }
        "maj" => ("explorer", PathBuf::from(UPDATE_PAGE)),
        "firmware" => ("explorer", PathBuf::from("https://www.playstation.com/en-us/support/hardware/ps3/system-software/")),
        _ => return Err(format!("{} {what}", tr(fr, "Unknown place:", "Lieu inconnu :"))),
    };
    Command::new(program).arg(path).spawn().map(|_| ()).map_err(|e| e.to_string())
}

fn main() {
    let folder = std::env::current_exe()
        .ok()
        .and_then(|exe| exe.parent().map(PathBuf::from))
        .unwrap_or_else(|| PathBuf::from("."));
    // The web view's data beside the game (portable); in a folder that is not a game's, in the
    // temporary directory, so that a misplaced launcher leaves nothing behind.
    move_user_files(&folder);
    let webview = if folder.join("PS3_GAME").exists() || folder.join(DATA).exists() {
        folder.join(USER).join(".lanceur-webview")
    } else {
        std::env::temp_dir().join("lanceur-motorstorm-webview")
    };
    let settings = Settings::load(&folder);
    let icon = window_icon(&folder);
    let title =tr(settings.fr(), "MotorStorm: Apocalypse — Launcher", "MotorStorm: Apocalypse — Lanceur");
    let launcher = Launcher {
        settings: Mutex::new(settings),
        games: Mutex::new(HashMap::new()),
        watch: Mutex::new(None),
        install: Mutex::new(Install::default()),
        folder,
    };
    tauri::Builder::default()
        .manage(launcher)
        .invoke_handler(tauri::generate_handler![state, save, play, stop, open, game_picture, game_background, pads, wheel_watch, wheel_unwatch, wheel_push, install_state, install_pick, install_start, install_stop])
        .setup(move |app| {
            let mut window = WebviewWindowBuilder::new(app, "main", WebviewUrl::App("index.html".into()))
                .title(title)
                .inner_size(900.0, 660.0)
                .min_inner_size(760.0, 520.0)
                .data_directory(webview);
            if let Some(icon) = icon {
                window = window.icon(icon)?;
            }
            window.build()?;
            Ok(())
        })
        .build(tauri::generate_context!())
        .expect("the launcher's window")
        .run(|app, event| {
            if let tauri::RunEvent::Exit = event {
                end_install(&app.state::<Launcher>());
            }
        });
}
