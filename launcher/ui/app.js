// The launcher's page. The Rust side (src-tauri/src/main.rs) owns the settings and the game
// process; this page shows them and sends every change back (command "save").
const { invoke } = window.__TAURI__.core;
const { listen } = window.__TAURI__.event;

const $ = (id) => document.getElementById(id);
let settings = null;
let running = [];
let playable = false;
let checks = [];
let screenSize = "";
let saveTimer = null;

// The page's text in its two languages (settings.lang: "en", the default, or "fr"). A key is
// used by an element of index.html through data-i18n (plain text), data-i18n-html (text with
// <em> / <b>), data-i18n-title or data-i18n-placeholder, or from this file through t(). The
// messages that come from the Rust side are translated there. The Dev settings carry their own
// two texts (DEV below).
const TEXT = {
  en: {
    title: "MotorStorm: Apocalypse — Launcher",
    brand: "PC version — launcher",
    nav_player: "Player",
    nav_multi: "Multiplayer",
    nav_display: "Display",
    nav_files: "Files",
    nav_dev: "Dev",
    folder_title: "The game folder",
    folder_lead: "The launcher uses the folder it is in: to choose another game folder, put Launcher.exe there, beside PS3_GAME.",
    open_folder: "Show in Explorer",
    install_title: "Install the game",
    install_title_again: "Install again, or update",
    game_old: "Your game is older than the launcher: update it",
    game_old_tip: (v, mine) => `The game was made with ${v || "a version before 0.8.6"}, this launcher is ${mine}. "Install again" (Files page) brings the fixes made since; your saves and settings stay.`,
    install_update: "Update the game",
    install_lead: "The launcher builds the game from your own disc and PS3 firmware. Allow about 30 minutes on a fast PC, more on a modest one, plus the downloads.",
    install_firmware: "PS3 firmware (PS3UPDAT.PUP)",
    install_firmware_help: "Free on PlayStation's website.",
    install_firmware_link: "Open the page",
    install_choose: "Choose…",
    install_updates: "Folder of the game's update packages (optional)",
    install_updates_help: "This copy of the disc lacks the 1.06 update (PS3_GAME\\INSDIR, DATA000.PKG to DATA005.PKG). If you have its six packages, 1.01 to 1.06, choose their folder: their names do not matter.",
    install_updates_download: "Download the packages that are missing from PlayStation's update server, as a PS3 does (685 MB at most)",
    install_work: "Work folder",
    install_work_help: "Tools, sources and build: about 5 GB. Short, without spaces or accents. Left empty: MotorStormBuild, at the root of this drive. It can be deleted afterwards.",
    install_work_caution: "The game is in this folder: do NOT delete it afterwards. An empty folder is safer.",
    install_tools: "Install Microsoft's C++ build tools if they are missing (3 to 6 GB on the Windows drive; Windows asks for permission)",
    install_start: "Install",
    install_resume: "Try again",
    install_stop: "Stop",
    install_wait: "Keep the launcher open. If you stop, the installation goes on from there next time.",
    install_step: (n, count, name, percent) => `Step ${n} of ${count}: ${name}${percent ? ` (${percent} %)` : ""}`,
    install_done: "The game is installed: press Play. The first launch takes about a minute more.",
    install_log: " Details: install.log in the work folder.",
    install_steps: {
      check: "checking the files", download: "downloading the tools", tools: "Microsoft's C++ tools", rpcs3: "firmware and 1.06 update",
      translate: "translating the game's code", build: "building the game", finish: "putting the game in its folder",
    },
    install_errors: {
      nogame: "The game is not here: put Launcher.exe in the folder that holds PS3_GAME.",
      region: "This is not the European version (BCES00484): the port only works with that one.",
      workdir: "This work folder does not suit: choose a short one, without spaces or accents.",
      noupdate: "Update packages of the game are missing: tick their download above, or choose the folder that holds them. Missing:",
      badupdate: "This update package is damaged: tick the download, or replace it.",
      nofirmware: "Choose the firmware file, PS3UPDAT.PUP.",
      badfirmware: "This file is not a PS3 firmware.",
      memory: "This PC does not have enough memory to build the game (8 GB at least).",
      disk: "Not enough free space (free / needed):",
      network: "A download failed: check the connection and try again.",
      download: "A downloaded file is not the expected one: try again.",
      tool: "One of the tools failed.",
      compiler: "Microsoft's C++ tools are missing: tick the box above, or install them yourself.",
      compilerinstall: "Microsoft's C++ tools are still incomplete. Restart the PC, then try again.",
      permission: "Windows did not get the permission to install Microsoft's tools.",
      firmwareinstall: "RPCS3 could not install this firmware.",
      updateinstall: "RPCS3 could not install the game's 1.06 update.",
      decrypt: "RPCS3 could not decrypt a file.",
      rpcs3: "RPCS3 did not answer.",
      translate: "The translation of the game's code failed.",
      build: "The build failed.",
      deploy: "The game could not be put in its folder.",
      stopped: "Installation stopped.",
      unexpected: "Something unexpected went wrong.",
    },
    open_save: "Save",
    open_save_tip: "Save, beside the exe: the game's save, the settings, the logs",
    open_log: "Log",
    open_log_tip: "Save\\run.log: what the game wrote the last time it ran",
    player_title: "Player",
    pseudo: "Player name",
    pseudo_help: "3 to 16 characters: unaccented letters, digits, - or _. This is the name the other players see.",
    game_lang: "Game language",
    game_lang_auto: "Automatic (the language of Windows)",
    game_lang_help: "The language of the game's menus and voices. It applies the next time the game starts.",
    lan_title: "Multiplayer",
    lan: "Multiplayer on the local network (no server)",
    net_ip: "Network card",
    net_ip_help: "Every PC must be on the same network. A virtual network (ZeroTier, Radmin VPN) = playing over the Internet.",
    peers: "Addresses of the other PCs <em>(optional)</em>",
    peers_example: "e.g. 192.168.1.20, 192.168.1.21",
    peers_help: "Only if the others' games do not show up in the game's search (a network without broadcast).",
    lan_hint: "In the game: open the multiplayer menu, then <b>host a private game</b> or <b>search for a game</b> to join. Firewall: UDP 3658 and 3659.",
    local_test_note: "The two-player test on this PC is on (Dev section): the card and the addresses above are not used.",
    picture_title: "Display",
    res: "Picture resolution",
    res_720: "1280 × 720 (HD, as on PS3)",
    res_help: "The size the game computes its picture at: the larger, the finer the picture (and the more work for the graphics card). Wider than 16:9 (a 21:9 or 32:9 screen): a race fills the whole width and shows more on the sides, the menus and the movies stay 16:9 between black bands. A wide picture needs a powerful PC: more of the track is drawn.",
    res_screen: "this screen",
    window: "Game window",
    window_size: "A window the size of the picture",
    window_full: "Full screen (borderless)",
    window_help: "In full screen the picture keeps its shape (16:9): black bars on the sides of a wider screen.",
    window_custom: "Window",
    fps_title: "Frame rate",
    fps_max: "Unlimited",
    fps_help: [
      "30 frames per second, as on PS3.",
      "Up to 60 frames per second (experimental): the game keeps its normal speed.",
      "Up to 144 frames per second in a race (experimental), as fast as the PC allows; the menus stay at 60.",
      "In a race, no limit but the screen's refresh rate (experimental), as fast as the PC allows; the menus stay at 60.",
    ],
    quality: "Distance quality",
    quality_max: "Maximum everywhere (experimental, powerful PC)",
    quality_game: "The game decides (as on PS3)",
    quality_min: "Minimum everywhere",
    quality_help: "How far objects, vehicles and shadows stay drawn and detailed, and whether the game may lower its resolution and particles when a frame is slow. Maximum (experimental): much less pop-in, but it needs a powerful PC, above all a fast processor; the heaviest circuits drop under 30 frames per second otherwise. Minimum: the settings of the four-player split screen.",
    movies: "Play the game's movies (logos, introduction, Festival)",
    nav_wheel: "Steering wheel",
    wheel_title: "Steering wheel",
    wheel: "Steering wheel",
    wheel_off: "None",
    wheel_auto: "Automatic (the first one plugged in)",
    wheel_help: "Experimental. The game sees a Logitech G27, whatever the brand: it then has its own wheel page (Options, Controller).",
    wheel_force: "Force feedback",
    wheel_force_off: "off",
    wheel_force_help: "The most the wheel may push, in percent of what it can do. Start low, above all with a direct drive wheel: it can hurt. The game has its own force setting too (Options, Controller). No force in the menus, on pause or when another window is active.",
    wheel_invert: "Inverted (the test below pushes to the right)",
    wheel_push: "Test: a short push to the left",
    wheel_push_done: "Sent. Wrong way: tick \"Inverted\".",
    wheel_push_failed: (why) => `No force feedback: ${why}`,
    wheel_pad: "The controller, when a wheel is plugged in",
    wheel_pad_helps: "Helps the wheel (same player: menus, start...)",
    wheel_pad_2: "Is player 2",
    wheel_pad_help: "The game makes the wheel player 1. In the first case, a second controller is player 2 of the split screen.",
    wheel_reset: "Back to the default assignment",
    wheel_none: "No steering wheel seen. Plug it in, switched on and in PC mode; if it is in the list above under another name, choose it there.",
    wheel_absent: (id) => `${id} (not plugged in)`,
    wheel_running: "The game is running: the assignment can be changed once it is closed.",
    wheel_seen: (name) => `${name}: move each control to check it, the bars follow. "Assign" to change one.`,
    wheel_pedals: (name) => `${name}: the pedals still have to be assigned (they differ from one brand to another).`,
    wheel_assign: "Assign",
    wheel_cancel: "Cancel",
    wheel_do_steer: "Turn the wheel to the LEFT...",
    wheel_do_pedal: "Press the pedal fully, then release it...",
    wheel_do_button: "Press the button...",
    wheel_axis: (n) => `Axis ${n}`,
    wheel_button: (n) => `Button ${n}`,
    wheel_hat: (n, arrow) => `Hat ${n} ${arrow}`,
    wheel_unset: "Not assigned",
    wheel_controls: { steer: "Steering", throttle: "Accelerator", brake: "Brake / reverse", clutch: "Handbrake (clutch pedal)", r1: "Right paddle (R1): boost", l1: "Left paddle (L1): back to the track", cross: "Cross: confirm", circle: "Circle: back", square: "Square", triangle: "Triangle", r2: "R2", l2: "L2", start: "Start: pause", select: "Select", r3: "R3", l3: "L3", up: "Up", down: "Down", left: "Left", right: "Right" },
    pad: "Controller",
    pad_all: "All controllers (the first one is player 1)",
    pad_1: "Controller 1 only", pad_2: "Controller 2 only", pad_3: "Controller 3 only", pad_4: "Controller 4 only",
    pad_help: "The controllers plugged in are named in the list (read again when you come back to it). Xbox-type ones are numbered in the order Windows gave them (the lit quarter of an Xbox pad's ring); PlayStation, Switch and other controllers come after them. With all controllers, a second one is player 2 of the split screen. In the two-player test on this PC each game takes its own (this one, and the next one for \"Player 2\"); with a single controller plugged in, it drives the game whose window is active.",
    pad_only: (name) => `${name} only`,
    pad_x_named: (n, name) => `Controller ${n} only: ${name}`,
    pad_absent: (label) => `${label} (not plugged in)`,
    pad_sdl_unknown: (n) => `Other controller ${n}`,
    aniso: "Texture filtering",
    aniso_game: "The game's own (as on PS3)",
    aniso_4: "Anisotropic 4×",
    aniso_8: "Anisotropic 8×",
    aniso_16: "Anisotropic 16×",
    aniso_help: "Keeps the road and the walls sharp when they are seen at a grazing angle. Nearly free on a recent graphics card.",
    aa: "Anti-aliasing",
    aa_none: "None",
    aa_fxaa: "FXAA (smooths the edges)",
    aa_smaa: "SMAA (sharper edges, textures untouched)",
    aa_fsr: "AMD FSR (temporal: the smoothest, also fences and foliage)",
    hdr: "HDR",
    hdr_off: "Off",
    hdr_100: "On, white at 100 nits (dark room)",
    hdr_150: "On, white at 150 nits",
    hdr_200: "On, white at 200 nits (usual)",
    hdr_250: "On, white at 250 nits",
    hdr_300: "On, white at 300 nits (bright room)",
    hdr_help: "Real HDR on a screen that Windows shows in HDR (turn it on in the Windows display settings, or Windows key + Alt + B, before starting the game); otherwise the picture stays standard. The sun, the sky, the reflections keep the light the console had to cut. Choose the brightness of white that suits your screen and your room: 200 is a good start. The first start with HDR prepares the graphics again (a few minutes).",
    mblur: "Motion blur",
    mblur_on: "On (as on the console)",
    mblur_off: "Off",
    mblur_help: "The game’s own motion blur: at speed the edges of the picture and the scenery close to the camera are blurred along the movement; the vehicles stay sharp. Also changed during the game (Options, PC Graphics).",
    framegen: "Frame generation",
    framegen_off: "Off",
    framegen_on: "AMD FSR (twice the pictures shown)",
    framegen_xess: "Intel XeSS (recommended, twice the pictures shown)",
    framegen_help: "One picture is made between two of the game’s, so 30 frames per second are shown as 60 (smoother motion; the game itself still runs at its own pace). Intel XeSS is the recommended one: the vehicles stay cleaner, above all during boost. It works on most graphics cards, not only Intel’s (GeForce GTX 10 series, Radeon RX 5000 series and later). AMD FSR is there for the other cards. Both add a little delay to the controls (about one frame).",
    aa_help: "Smooths the staircase edges of the 3D scene; the menus and the race display are not touched. SMAA keeps the textures sharp, FXAA softens the whole picture a little. Light for the graphics card. For the finest lines (cables, foliage) add a render scale of 1.5 ×.",
    ssaa: "Render scale",
    ssaa_05: "0.5 × + AMD FSR (a quarter of the pixels)",
    ssaa_067: "0.67 × + AMD FSR (under half the pixels)",
    ssaa_075: "0.75 × + AMD FSR (just over half the pixels)",
    ssaa_none: "1 × (the picture's size)",
    ssaa_15: "1.5 × (2.25 times the pixels)",
    ssaa_2: "2 × (4 times the pixels)",
    ssaa_help: "Above 1 ×: the scene is computed larger than the picture, then reduced (supersampling): the finest edges and the least shimmering, but the most expensive option for the graphics card (2 × in Full HD = the work of 4K). Under 1 ×: computed smaller and enlarged again by AMD FidelityFX Super Resolution 1.0, for a graphics card that cannot keep up; it does not lighten the processor's work.",
    sharpen: "FSR sharpening",
    sharpen_auto: "Auto (with the reduced render scales)",
    sharpen_off: "None",
    sharpen_low: "Low",
    sharpen_medium: "Medium",
    sharpen_high: "High",
    sharpen_help: "AMD FSR's contrast-adaptive sharpening (RCAS) on the whole picture; also at 1 ×. Nearly free.",
    glyphs: "Button pictograms",
    glyphs_auto: "Automatic (from the controller plugged in)",
    glyphs_ps: "PlayStation (as on PS3)",
    glyphs_xbox: "Xbox",
    glyphs_help: "The buttons the game shows in its menus and in a race. Automatic: PlayStation ones when a PlayStation controller is plugged in, Xbox ones otherwise. Also in the game: Options, PC GRAPHICS.",
    fps_counter: "Frame counter",
    fps_counter_none: "None",
    fps_counter_tl: "Top left",
    fps_counter_tr: "Top right",
    fps_counter_help: "Shows on the picture how many frames per second the game draws (refreshed every second). It is never in your photos.",
    dev_title: "Dev",
    dev_lead: "Settings to find the cause of a problem or to measure. Leave them as they are to play: each one shows its default, and a changed one is marked.",
    dev_cat_more: "More variables",
    extra: "More variables <em>(one per line: NAME=value)</em>",
    extra_help: "They come last: a variable written here wins over the same one above.",
    dev_reset: "Put every Dev setting back to its default",
    dev_changed: "changed",
    dev_default: "default",
    dev_badge_tip: (n) => `${n} Dev setting${n > 1 ? "s" : ""} not at the default`,
    files_bad: (n) => `⚠ ${n} missing file${n > 1 ? "s" : ""}`,
    files_warn: (n) => `! ${n} optional file${n > 1 ? "s" : ""} missing`,
    files_tip: "Click to see what is wrong",
    stop: "Stop the game",
    play: "▶ Play",
    play2: "▶ Player 2",
    playing: "The game is running…",
    automatic: "Automatic",
    playtime: (time, n) => `Play time: ${time} (${n} session${n > 1 ? "s" : ""})`,
    update: (v) => `⬆ Version ${v} available`,
    update_tip: (v, mine) => `A newer version of the port exists (${v}; this one is ${mine}). Click to see what changed. Nothing is downloaded: the game folder is updated by hand.`,
    missing: "Something is missing in the game folder: see the Files section.",
    starting: "The game is starting: the window takes a moment to appear, the title screen comes after about a minute.",
    starting2: (name) => `The second game is starting (player ${name}).`,
    ended: (game, time) => `Game ${game}ended after ${time}.`,
    stopped: (game, time, code) => `Game ${game}stopped (code ${code}) after ${time}.`,
  },
  fr: {
    title: "MotorStorm: Apocalypse — Lanceur",
    brand: "Version PC — lanceur",
    nav_player: "Joueur",
    nav_multi: "Multijoueur",
    nav_display: "Affichage",
    nav_files: "Fichiers",
    nav_dev: "Dev",
    folder_title: "Le dossier du jeu",
    folder_lead: "Le lanceur utilise le dossier où il se trouve : pour choisir un autre dossier du jeu, y poser Launcher.exe, à côté de PS3_GAME.",
    open_folder: "Ouvrir dans l'Explorateur",
    install_title: "Installer le jeu",
    install_title_again: "Réinstaller ou mettre à jour",
    game_old: "Votre jeu est plus ancien que le lanceur : mettez-le à jour",
    game_old_tip: (v, mine) => `Le jeu a été fait avec ${v ? "la " + v : "une version d'avant la 0.8.6"}, ce lanceur est en ${mine}. « Réinstaller » (page Fichiers) apporte les corrections faites depuis ; vos sauvegardes et vos réglages restent.`,
    install_update: "Mettre le jeu à jour",
    install_lead: "Le lanceur fabrique le jeu à partir de votre disque et du firmware PS3. Comptez environ 30 minutes sur un PC rapide, plus sur un PC modeste, sans les téléchargements.",
    install_firmware: "Firmware PS3 (PS3UPDAT.PUP)",
    install_firmware_help: "Gratuit sur le site de PlayStation.",
    install_firmware_link: "Ouvrir la page",
    install_choose: "Choisir…",
    install_updates: "Dossier des paquets de mise à jour du jeu (facultatif)",
    install_updates_help: "Il manque la mise à jour 1.06 dans cette copie du disque (PS3_GAME\\INSDIR, DATA000.PKG à DATA005.PKG). Si vous avez ses six paquets, 1.01 à 1.06, choisissez leur dossier : leurs noms n'ont pas d'importance.",
    install_updates_download: "Télécharger les paquets qui manquent sur le serveur de mises à jour de PlayStation, comme le fait une PS3 (685 Mo au plus)",
    install_work: "Dossier de travail",
    install_work_help: "Outils, sources et compilation : environ 5 Go. Court, sans espace ni accent. Vide : MotorStormBuild, à la racine de ce disque. Il peut être supprimé ensuite.",
    install_work_caution: "Le jeu est dans ce dossier : ne le supprimez PAS ensuite. Un dossier vide est plus sûr.",
    install_tools: "Installer les outils C++ de Microsoft s'ils manquent (3 à 6 Go sur le disque de Windows ; Windows demande l'autorisation)",
    install_start: "Installer",
    install_resume: "Réessayer",
    install_stop: "Arrêter",
    install_wait: "Laissez le lanceur ouvert. Si vous arrêtez, l'installation reprendra où elle en était.",
    install_step: (n, count, name, percent) => `Étape ${n} sur ${count} : ${name}${percent ? ` (${percent} %)` : ""}`,
    install_done: "Le jeu est installé : appuyez sur Jouer. Le premier lancement prend environ une minute de plus.",
    install_log: " Détails : install.log dans le dossier de travail.",
    install_steps: {
      check: "vérification des fichiers", download: "téléchargement des outils", tools: "outils C++ de Microsoft", rpcs3: "firmware et mise à jour 1.06",
      translate: "traduction du code du jeu", build: "compilation du jeu", finish: "mise en place dans le dossier du jeu",
    },
    install_errors: {
      nogame: "Le jeu n'est pas ici : posez Launcher.exe dans le dossier qui contient PS3_GAME.",
      region: "Ce n'est pas la version européenne (BCES00484) : le portage ne marche qu'avec celle-là.",
      workdir: "Ce dossier de travail ne convient pas : choisissez-en un court, sans espace ni accent.",
      noupdate: "Il manque des paquets de mise à jour du jeu : cochez leur téléchargement ci-dessus, ou choisissez le dossier où ils sont. Manquants :",
      badupdate: "Ce paquet de mise à jour est abîmé : cochez le téléchargement, ou remplacez-le.",
      nofirmware: "Choisissez le fichier du firmware, PS3UPDAT.PUP.",
      badfirmware: "Ce fichier n'est pas un firmware de PS3.",
      memory: "Ce PC n'a pas assez de mémoire pour compiler le jeu (8 Go au moins).",
      disk: "Pas assez de place (libre / nécessaire) :",
      network: "Un téléchargement a échoué : vérifiez la connexion et réessayez.",
      download: "Un fichier téléchargé n'est pas celui attendu : réessayez.",
      tool: "Un des outils a échoué.",
      compiler: "Les outils C++ de Microsoft manquent : cochez la case ci-dessus, ou installez-les vous-même.",
      compilerinstall: "Les outils C++ de Microsoft sont encore incomplets. Redémarrez le PC, puis réessayez.",
      permission: "Windows n'a pas eu l'autorisation d'installer les outils de Microsoft.",
      firmwareinstall: "RPCS3 n'a pas pu installer ce firmware.",
      updateinstall: "RPCS3 n'a pas pu installer la mise à jour 1.06 du jeu.",
      decrypt: "RPCS3 n'a pas pu déchiffrer un fichier.",
      rpcs3: "RPCS3 n'a pas répondu.",
      translate: "La traduction du code du jeu a échoué.",
      build: "La compilation a échoué.",
      deploy: "Le jeu n'a pas pu être mis dans son dossier.",
      stopped: "Installation arrêtée.",
      unexpected: "Une erreur inattendue s'est produite.",
    },
    open_save: "Sauvegarde",
    open_save_tip: "Save, à côté de l'exe : la sauvegarde du jeu, les réglages, les journaux",
    open_log: "Journal",
    open_log_tip: "Save\\run.log : ce que le jeu a écrit à son dernier lancement",
    player_title: "Joueur",
    pseudo: "Pseudo",
    pseudo_help: "3 à 16 caractères : lettres sans accent, chiffres, - ou _. C'est le nom que voient les autres joueurs.",
    game_lang: "Langue du jeu",
    game_lang_auto: "Automatique (la langue de Windows)",
    game_lang_help: "La langue des menus et des voix du jeu. Elle s'applique au prochain lancement du jeu.",
    lan_title: "Multijoueur",
    lan: "Multijoueur en réseau local (sans serveur)",
    net_ip: "Carte réseau",
    net_ip_help: "Tous les PC doivent être sur le même réseau. Un réseau virtuel (ZeroTier, Radmin VPN) = jouer par Internet.",
    peers: "Adresses des autres PC <em>(facultatif)</em>",
    peers_example: "ex. 192.168.1.20, 192.168.1.21",
    peers_help: "Seulement si les parties des autres n'apparaissent pas dans « Trouver une partie » (réseau sans diffusion).",
    lan_hint: "En jeu : <b>Pour le fun → Multijoueur → Partie privée</b> pour héberger, <b>Trouver une partie</b> pour rejoindre. Pare-feu : UDP 3658 et 3659.",
    local_test_note: "Le test à deux sur ce PC est activé (section Dev) : la carte et les adresses ci-dessus ne servent pas.",
    picture_title: "Affichage",
    res: "Résolution de l'image",
    res_720: "1280 × 720 (HD, comme sur PS3)",
    res_help: "La taille à laquelle le jeu calcule son image : plus elle est grande, plus l'image est fine (et plus la carte graphique travaille). Plus large que le 16:9 (écran 21:9 ou 32:9) : la course occupe toute la largeur et montre plus sur les côtés, les menus et les films restent en 16:9 entre deux bandes noires. Une image large demande une machine musclée : une plus grande partie du circuit est dessinée.",
    res_screen: "cet écran",
    window: "Fenêtre du jeu",
    window_size: "Fenêtre à la taille de l'image",
    window_full: "Plein écran (sans bordure)",
    window_help: "En plein écran l'image garde ses proportions (16:9) : bandes noires sur les côtés d'un écran plus large.",
    window_custom: "Fenêtre",
    fps_title: "Images par seconde",
    fps_max: "Illimité",
    fps_help: [
      "30 images par seconde, comme sur PS3.",
      "Jusqu'à 60 images par seconde (expérimental) : le jeu garde sa vitesse normale.",
      "Jusqu'à 144 images par seconde en course (expérimental), aussi vite que le PC le permet ; les menus restent à 60.",
      "En course, pas d'autre limite que la fréquence de l'écran (expérimental), aussi vite que le PC le permet ; les menus restent à 60.",
    ],
    quality: "Qualité de distance",
    quality_max: "Tout au maximum (expérimental, machine musclée)",
    quality_game: "Le jeu décide (comme sur PS3)",
    quality_min: "Tout au minimum",
    quality_help: "Jusqu'où les objets, les véhicules et les ombres restent affichés et détaillés, et si le jeu peut baisser sa résolution et ses particules quand une image est lente. Maximum (expérimental) : beaucoup moins d'apparitions soudaines, mais il demande une machine musclée, surtout un processeur rapide ; sinon les circuits les plus lourds passent sous 30 images par seconde. Minimum : les réglages de l'écran partagé à quatre.",
    movies: "Jouer les films du jeu (logos, introduction, Festival)",
    nav_wheel: "Volant",
    wheel_title: "Volant",
    wheel: "Volant",
    wheel_off: "Aucun",
    wheel_auto: "Automatique (le premier branché)",
    wheel_help: "Expérimental. Le jeu voit un Logitech G27, quelle que soit la marque : il propose alors sa propre page de volant (Options, Manette).",
    wheel_force: "Retour de force",
    wheel_force_off: "coupé",
    wheel_force_help: "Le maximum que le volant peut pousser, en pourcentage de ce dont il est capable. Commencez bas, surtout avec un volant direct drive : il peut blesser. Le jeu a aussi son propre réglage de force (Options, Manette). Aucune force dans les menus, en pause ou quand une autre fenêtre est active.",
    wheel_invert: "Inversé (le test ci-dessous pousse à droite)",
    wheel_push: "Test : une courte poussée à gauche",
    wheel_push_done: "Envoyé. Mauvais sens : cochez « Inversé ».",
    wheel_push_failed: (why) => `Pas de retour de force : ${why}`,
    wheel_pad: "La manette, quand un volant est branché",
    wheel_pad_helps: "Aide le volant (même joueur : menus, start...)",
    wheel_pad_2: "Est le joueur 2",
    wheel_pad_help: "Le jeu fait du volant le joueur 1. Dans le premier cas, une deuxième manette est le joueur 2 de l'écran partagé.",
    wheel_reset: "Revenir aux commandes par défaut",
    wheel_none: "Aucun volant vu. Branchez-le, allumé et en mode PC ; s'il est dans la liste ci-dessus sous un autre nom, choisissez-le là.",
    wheel_absent: (id) => `${id} (non branché)`,
    wheel_running: "Le jeu tourne : les commandes se changent une fois qu'il est fermé.",
    wheel_seen: (name) => `${name} : bougez chaque commande pour la vérifier, les barres suivent. « Choisir » pour en changer une.`,
    wheel_pedals: (name) => `${name} : il reste à choisir les pédales (elles diffèrent d'une marque à l'autre).`,
    wheel_assign: "Choisir",
    wheel_cancel: "Annuler",
    wheel_do_steer: "Tournez le volant à GAUCHE...",
    wheel_do_pedal: "Enfoncez la pédale à fond, puis relâchez-la...",
    wheel_do_button: "Appuyez sur le bouton...",
    wheel_axis: (n) => `Axe ${n}`,
    wheel_button: (n) => `Bouton ${n}`,
    wheel_hat: (n, arrow) => `Croix ${n} ${arrow}`,
    wheel_unset: "Non choisi",
    wheel_controls: { steer: "Direction", throttle: "Accélérateur", brake: "Frein / marche arrière", clutch: "Frein à main (embrayage)", r1: "Palette droite (R1) : boost", l1: "Palette gauche (L1) : retour sur la piste", cross: "Croix : valider", circle: "Rond : retour", square: "Carré", triangle: "Triangle", r2: "R2", l2: "L2", start: "Start : pause", select: "Select", r3: "R3", l3: "L3", up: "Haut", down: "Bas", left: "Gauche", right: "Droite" },
    pad: "Manette",
    pad_all: "Toutes les manettes (la première est le joueur 1)",
    pad_1: "Manette 1 seulement", pad_2: "Manette 2 seulement", pad_3: "Manette 3 seulement", pad_4: "Manette 4 seulement",
    pad_help: "Les manettes branchées sont nommées dans la liste (relue quand vous y revenez). Celles de type Xbox sont numérotées dans l'ordre donné par Windows (le quart allumé de l'anneau d'une manette Xbox) ; les manettes PlayStation, Switch et autres viennent après elles. Avec toutes les manettes, une deuxième est le joueur 2 de l'écran partagé. Dans le test à deux sur ce PC, chaque jeu prend la sienne (celle-ci, et la suivante pour « Joueur 2 ») ; avec une seule manette branchée, elle pilote le jeu dont la fenêtre est active.",
    pad_only: (name) => `${name} seulement`,
    pad_x_named: (n, name) => `Manette ${n} seulement : ${name}`,
    pad_absent: (label) => `${label} (non branchée)`,
    pad_sdl_unknown: (n) => `Autre manette ${n}`,
    aniso: "Filtrage des textures",
    aniso_game: "Celui du jeu (comme sur PS3)",
    aniso_4: "Anisotrope 4×",
    aniso_8: "Anisotrope 8×",
    aniso_16: "Anisotrope 16×",
    aniso_help: "Garde la route et les murs nets quand ils sont vus en biais. Presque gratuit sur une carte graphique récente.",
    aa: "Anti-crénelage",
    aa_none: "Aucun",
    aa_fxaa: "FXAA (adoucit les contours)",
    aa_smaa: "SMAA (contours plus nets, textures intactes)",
    aa_fsr: "AMD FSR (temporel : le plus lisse, grillages et feuillages compris)",
    hdr: "HDR",
    hdr_off: "Non",
    hdr_100: "Oui, blanc à 100 nits (pièce sombre)",
    hdr_150: "Oui, blanc à 150 nits",
    hdr_200: "Oui, blanc à 200 nits (habituel)",
    hdr_250: "Oui, blanc à 250 nits",
    hdr_300: "Oui, blanc à 300 nits (pièce claire)",
    hdr_help: "Vrai HDR sur un écran que Windows affiche en HDR (à activer dans les paramètres d’affichage de Windows, ou touche Windows + Alt + B, avant de lancer le jeu) ; sinon l’image reste standard. Le soleil, le ciel, les reflets gardent la lumière que la console devait couper. Choisissez la luminosité du blanc qui convient à votre écran et à votre pièce : 200 est un bon départ. Le premier lancement avec le HDR prépare à nouveau les graphismes (quelques minutes).",
    mblur: "Flou de mouvement",
    mblur_on: "Oui (comme sur la console)",
    mblur_off: "Non",
    mblur_help: "Le flou de mouvement du jeu : en vitesse, les bords de l’image et le décor proche de la caméra sont flous dans le sens du mouvement ; les véhicules restent nets. Se change aussi en jeu (Options, Graphismes PC).",
    framegen: "Génération d’images",
    framegen_off: "Non",
    framegen_on: "AMD FSR (deux fois plus d’images affichées)",
    framegen_xess: "Intel XeSS (conseillé, deux fois plus d’images affichées)",
    framegen_help: "Une image est fabriquée entre deux images du jeu, donc 30 images par seconde sont affichées comme 60 (mouvement plus fluide ; le jeu lui-même garde son rythme). Intel XeSS est le choix conseillé : les véhicules restent plus nets, surtout pendant le turbo. Il fonctionne sur la plupart des cartes graphiques, pas seulement celles d’Intel (GeForce GTX série 10, Radeon RX série 5000 et suivantes). AMD FSR est là pour les autres cartes. Les deux ajoutent un petit délai aux commandes (environ une image).",
    aa_help: "Adoucit les contours en escalier de la scène 3D ; les menus et l'affichage de course ne sont pas touchés. Le SMAA garde les textures nettes, le FXAA adoucit un peu toute l'image. Léger pour la carte graphique. Pour les traits les plus fins (câbles, feuillages), ajouter une échelle de rendu de 1,5 ×.",
    ssaa: "Échelle de rendu",
    ssaa_05: "0,5 × + AMD FSR (un quart des pixels)",
    ssaa_067: "0,67 × + AMD FSR (moins de la moitié des pixels)",
    ssaa_075: "0,75 × + AMD FSR (un peu plus de la moitié des pixels)",
    ssaa_none: "1 × (la taille de l'image)",
    ssaa_15: "1,5 × (2,25 fois plus de pixels)",
    ssaa_2: "2 × (4 fois plus de pixels)",
    ssaa_help: "Au-dessus de 1 × : la scène est calculée plus grande que l'image, puis réduite (suréchantillonnage) : les contours les plus fins et le moins de scintillement, mais l'option la plus coûteuse pour la carte graphique (2 × en Full HD = le travail de la 4K). Sous 1 × : calculée plus petite et agrandie par AMD FidelityFX Super Resolution 1.0, pour une carte graphique qui ne suit pas ; cela n'allège pas le travail du processeur.",
    sharpen: "Netteté FSR",
    sharpen_auto: "Auto (avec les échelles réduites)",
    sharpen_off: "Aucune",
    sharpen_low: "Faible",
    sharpen_medium: "Moyenne",
    sharpen_high: "Forte",
    sharpen_help: "L'accentuation adaptative au contraste d'AMD FSR (RCAS) sur toute l'image ; aussi à 1 ×. Presque gratuite.",
    glyphs: "Pictogrammes des boutons",
    glyphs_auto: "Automatique (selon la manette branchée)",
    glyphs_ps: "PlayStation (comme sur PS3)",
    glyphs_xbox: "Xbox",
    glyphs_help: "Les boutons que le jeu montre dans ses menus et en course. Automatique : ceux de PlayStation quand une manette PlayStation est branchée, ceux de Xbox sinon. Aussi dans le jeu : Options, GRAPHISMES PC.",
    fps_counter: "Compteur d'images par seconde",
    fps_counter_none: "Aucun",
    fps_counter_tl: "En haut à gauche",
    fps_counter_tr: "En haut à droite",
    fps_counter_help: "Affiche sur l'image combien d'images par seconde le jeu dessine (mis à jour chaque seconde). Il n'apparaît jamais sur tes photos.",
    dev_title: "Dev",
    dev_lead: "Des réglages pour trouver la cause d'un problème ou pour mesurer. Pour jouer, les laisser tels quels : chacun montre sa valeur par défaut, et un réglage changé est signalé.",
    dev_cat_more: "Variables supplémentaires",
    extra: "Variables supplémentaires <em>(une par ligne : NOM=valeur)</em>",
    extra_help: "Elles passent en dernier : une variable écrite ici l'emporte sur la même plus haut.",
    dev_reset: "Remettre tous les réglages Dev par défaut",
    dev_changed: "changé",
    dev_default: "par défaut",
    dev_badge_tip: (n) => `${n} réglage${n > 1 ? "s" : ""} Dev pas à sa valeur par défaut`,
    files_bad: (n) => `⚠ ${n} fichier${n > 1 ? "s" : ""} manquant${n > 1 ? "s" : ""}`,
    files_warn: (n) => `! ${n} fichier${n > 1 ? "s" : ""} facultatif${n > 1 ? "s" : ""} manquant${n > 1 ? "s" : ""}`,
    files_tip: "Cliquer pour voir ce qui ne va pas",
    stop: "Arrêter le jeu",
    play: "▶ Jouer",
    play2: "▶ Joueur 2",
    playing: "Le jeu tourne…",
    automatic: "Automatique",
    playtime: (time, n) => `Temps de jeu : ${time} (${n} partie${n > 1 ? "s" : ""})`,
    update: (v) => `⬆ Version ${v} disponible`,
    update_tip: (v, mine) => `Une version plus récente du portage existe (${v} ; celle-ci est la ${mine}). Clic : voir ce qui a changé. Rien n'est téléchargé : le dossier du jeu se met à jour à la main.`,
    missing: "Il manque quelque chose dans le dossier du jeu : voir la section Fichiers.",
    starting: "Le jeu démarre : la fenêtre met un moment à s'afficher, l'écran titre arrive après environ une minute.",
    starting2: (name) => `Le deuxième jeu démarre (joueur ${name}).`,
    ended: (game, time) => `Jeu ${game}terminé après ${time}.`,
    stopped: (game, time, code) => `Jeu ${game}arrêté (code ${code}) après ${time}.`,
  },
};

// The Dev section: the game's variables worth changing by hand, by category. Every one of them
// is a variable of the game (port\run.bat and port\portable.cpp say what they do; the toolkit
// patches in docs\toolkit-patches.md). settings.dev holds only the ones that are NOT at their
// default ({NAME: value}): a setting back at its default is removed, so the game's own default
// applies.
//   toggle: on = the value when ticked, off = when unticked (null = the variable is not set);
//           def = ticked or not by default.
//   choice: options [value, en, fr]; "" = the default (not set).
//   setting: a launcher setting of its own (settings[key], a boolean), not a variable.
const DEV = [
  {
    en: "Freezes", fr: "Gels",
    items: [
      { env: "RSX_ASYNC", type: "toggle", def: true, on: null, off: "0",
        en: ["Rendering on its own thread", "+10 to 15 % frames per second. Untick after a freeze or a picture defect."],
        fr: ["Rendu sur un thread à part", "+10 à 15 % d'images par seconde. Décocher en cas de gel ou de défaut d'image."] },
      { env: "SPU_ASYNC_POOL", type: "toggle", def: true, on: null, off: "0",
        en: ["SPU tasks on reused threads", "The game's SPU tasks run on threads kept from one task to the next. Untick after a freeze (the first thing to try)."],
        fr: ["Tâches SPU sur des threads réutilisés", "Les tâches SPU du jeu tournent sur des threads gardés d'une tâche à l'autre. Décocher en cas de gel (la première chose à essayer)."] },
      { env: "PS3RECOMP_SPURS_WORKER_WAKE", type: "toggle", def: true, on: null, off: "0",
        en: ["Wake only the SPU worker that has work", "Faster when the car stands still. Untick after a freeze that the two settings above do not cure."],
        fr: ["Ne réveiller que le worker SPU qui a du travail", "Plus rapide à l'arrêt. Décocher en cas de gel que les deux réglages ci-dessus ne guérissent pas."] },
      { env: "SPURS_MAXCONT", type: "choice",
        options: [
          ["", "4 SPUs for the game's jobs (default)", "4 SPU pour les tâches du jeu (par défaut)"],
          ["EvoDefault:2", "2 SPUs (the earlier setting)", "2 SPU (l'ancien réglage)"],
          ["none", "The game's own values: 1 SPU (very slow)", "Les valeurs du jeu : 1 SPU (très lent)"],
        ],
        en: ["SPUs given to the game's jobs", "How many SPUs run the physics and animation jobs at the same time. Try 2 if the physics or the animations look wrong, or after a freeze."],
        fr: ["SPU donnés aux tâches du jeu", "Combien de SPU font tourner en même temps les tâches de physique et d'animation. Essayer 2 si la physique ou les animations semblent fausses, ou après un gel."] },
    ],
  },
  {
    en: "Picture", fr: "Image",
    items: [
      { env: "GEO_CACHE", type: "toggle", def: true, on: null, off: "0",
        en: ["Geometry cache", "Keeps the converted 3D models from one frame to the next (+1 to +3 frames per second). Untick if objects are missing or wrong."],
        fr: ["Cache de géométrie", "Garde d'une image à l'autre les modèles 3D déjà convertis (+1 à +3 images par seconde). Décocher si des objets manquent ou sont faux."] },
      { env: "TEX3D", type: "toggle", def: true, on: null, off: "0",
        en: ["3D textures", "The soft contact shadows under the vehicles. Unticked: the old dark squares come back (to compare)."],
        fr: ["Textures 3D", "Les ombres douces sous les véhicules. Décoché : les anciens carrés sombres reviennent (pour comparer)."] },
    ],
  },
  {
    en: "Display and latency", fr: "Affichage et latence",
    items: [
      { env: "D3D12_FRAME_LATENCY", type: "toggle", def: true, on: null, off: "0",
        en: ["One frame at most waiting to be shown", "Less delay between the pad and the screen. Unticked: Windows queues up to 3 frames (as before)."],
        fr: ["Une image au plus en attente d'affichage", "Moins de délai entre la manette et l'écran. Décoché : Windows garde jusqu'à 3 images en file (comme avant)."] },
      { env: "D3D12_VSYNC", type: "toggle", def: true, on: null, off: "0",
        en: ["Vertical sync", "Each frame waits for the screen's refresh. Unticked: tearing, but frames show at once (to measure the latency or the frame rate past the screen's)."],
        fr: ["Synchronisation verticale", "Chaque image attend le rafraîchissement de l'écran. Décoché : déchirures, mais les images s'affichent aussitôt (pour mesurer la latence ou dépasser la fréquence de l'écran)."] },
    ],
  },
  {
    en: "Speed and measurement", fr: "Vitesse et mesure",
    items: [
      { env: "PS3_USLEEP_SPIN", type: "toggle", def: true, on: null, off: "0",
        en: ["Short waits without a system call", "Waits under 1 ms spin on the processor: +2 to 5 %. Untick on a laptop on battery or to compare."],
        fr: ["Attentes courtes sans appel système", "Les attentes de moins d'1 ms tournent sur le processeur : +2 à 5 %. Décocher sur un portable sur batterie ou pour comparer."] },
      { env: "SPU_MFC_LOOKUP_CACHE", type: "toggle", def: true, on: null, off: "0",
        en: ["SPU channel cache", "Each SPU memory transfer finds its engine without a lock. Untick only to compare."],
        fr: ["Cache des canaux SPU", "Chaque transfert mémoire d'un SPU retrouve son moteur sans verrou. Décocher seulement pour comparer."] },
      { env: "PORT_JOBMODS", type: "toggle", def: true, on: null, off: "0",
        en: ["Recompiled SPU jobs", "Unticked: the SPU jobs run on the interpreter, about 25 times slower. Only to tell a recompilation bug from a game bug."],
        fr: ["Tâches SPU recompilées", "Décoché : les tâches SPU passent par l'interpréteur, environ 25 fois plus lent. Seulement pour distinguer un bug de recompilation d'un bug du jeu."] },
      { env: "GCM_SEMA_ACQUIRE", type: "toggle", def: true, on: null, off: "0",
        en: ["The game's 30 FPS limiter", "Unticked: no cap, the game runs too fast above 30 FPS (with 30 frames per second). Only to measure what the PC can do."],
        fr: ["Limiteur à 30 FPS du jeu", "Décoché : plus de plafond, le jeu va trop vite au-dessus de 30 FPS (en mode 30 images par seconde). Seulement pour mesurer ce que le PC peut faire."] },
    ],
  },
  {
    en: "Log", fr: "Journal",
    items: [
      { env: "PORT_GAME_LOG", type: "toggle", def: false, on: "1", off: null,
        en: ["The game's debug messages", "What the game itself prints (\"[game]\" lines of the log): useful to understand an error or a network problem."],
        fr: ["Messages de débogage du jeu", "Ce que le jeu écrit lui-même (lignes « [game] » du journal) : utile pour comprendre une erreur ou un problème réseau."] },
      { env: "RSX_HITCH", type: "toggle", def: false, on: "45", off: null,
        en: ["Note the long frames", "One \"[HITCH]\" line in the log for every frame longer than 45 ms, with where the time went: for stutters."],
        fr: ["Noter les images longues", "Une ligne « [HITCH] » dans le journal pour chaque image de plus de 45 ms, avec où le temps est passé : pour les saccades."] },
    ],
  },
  {
    en: "Network and menus", fr: "Réseau et menus",
    items: [
      { key: "local_test", type: "setting",
        en: ["Two-player test on this PC", "Two games on this PC, each with its own save (a \"Player 2\" button appears). Not for playing between PCs."],
        fr: ["Test à deux sur ce PC", "Deux jeux sur ce PC, chacun avec sa sauvegarde (un bouton « Joueur 2 » apparaît). Pas pour jouer entre PC."] },
      { env: "PORT_PSARC_PATCHES", type: "toggle", def: true, on: null, off: "0",
        en: ["The port's menus (recomp\\psarc_patches.bin)", "The menus changed for the LAN games and the results. Unticked: the disc's menus as they are."],
        fr: ["Les menus du portage (recomp\\psarc_patches.bin)", "Les menus modifiés pour les parties en réseau local et les résultats. Décoché : les menus du disque tels quels."] },
    ],
  },
];

function lang() {
  return settings && settings.lang === "fr" ? "fr" : "en";
}

function t(key, ...args) {
  const text = TEXT[lang()][key] ?? TEXT.en[key] ?? key;
  return typeof text === "function" ? text(...args) : text;
}

// Puts the chosen language in every element that names a key. The strings of data-i18n-html
// are the constants of TEXT above, never something read from a file or typed by the player.
function showLanguage() {
  document.documentElement.lang = lang();
  document.title = t("title");
  for (const e of document.querySelectorAll("[data-i18n]")) e.textContent = t(e.dataset.i18n);
  for (const e of document.querySelectorAll("[data-i18n-html]")) e.innerHTML = t(e.dataset.i18nHtml);
  for (const e of document.querySelectorAll("[data-i18n-title]")) e.title = t(e.dataset.i18nTitle);
  for (const e of document.querySelectorAll("[data-i18n-placeholder]")) e.placeholder = t(e.dataset.i18nPlaceholder);
  $("lang").value = lang();
  showUpdate();
  showGameOld();
}

function message(text, error = false) {
  $("message").textContent = text || "";
  $("message").classList.toggle("error", error);
}

function duration(seconds) {
  const h = Math.floor(seconds / 3600), m = Math.floor((seconds % 3600) / 60);
  return h ? `${h} h ${String(m).padStart(2, "0")}` : `${m} min`;
}

// --- sections ---

function go(page) {
  for (const s of document.querySelectorAll("[data-page]")) s.hidden = s.dataset.page !== page;
  for (const b of document.querySelectorAll(".nav")) b.classList.toggle("active", b.dataset.go === page);
  try { sessionStorage.setItem("page", page); } catch {}
  watchWheelPage();
}

// --- files ---

function showChecks() {
  const list = $("checks");
  list.replaceChildren();
  for (const c of checks) {
    const li = document.createElement("li");
    li.className = c.ok ? "ok" : c.needed ? "missing" : "optional";
    li.textContent = c.name;
    if (!c.ok) {
      const small = document.createElement("small");
      small.textContent = c.detail;
      li.append(small);
    }
    list.append(li);
  }
  // The indicator in the top bar and the badge of the Files section: red for a missing piece the
  // game needs, orange for an optional one.
  const bad = checks.filter((c) => !c.ok && c.needed).length;
  const warn = checks.filter((c) => !c.ok && !c.needed).length;
  const alert = $("files-alert"), badge = $("files-badge");
  alert.hidden = badge.hidden = !(bad || warn);
  alert.classList.toggle("bad", bad > 0);
  badge.classList.toggle("bad", bad > 0);
  alert.textContent = bad ? t("files_bad", bad) : t("files_warn", warn);
  alert.title = t("files_tip");
  badge.textContent = String(bad || warn);
}

// --- installation (scripts/install_game.ps1, run by the Rust side) ---

let install = { running: false, step: 0, error: "", done: false };

// The work folder may be deleted once the game runs, unless the game's folder is it, or is inside it.
let gameFolder = "";
let gameOld = false, gameVersion = "";
let updateMissing = false;   // PS3_GAME\INSDIR without its six packages
function showWorkCaution() {
  const plain = (p) => {
    const parts = [];
    for (const x of p.trim().toLowerCase().split(/[\\/]+/)) {
      if (x === "..") { if (parts.length > 1) parts.pop(); } else if (x && x !== ".") parts.push(x.replace(/[. ]+$/, ""));
    }
    return parts.join("\\") + "\\";
  };
  const work = $("install-work").value;
  $("install-work-caution").hidden = !(work.trim() && gameFolder && plain(gameFolder).startsWith(plain(work)));
}
$("install-work").addEventListener("input", showWorkCaution);

function showInstall() {
  const busy = install.running;
  $("install-card").querySelector("h2").textContent = t(playable ? "install_title_again" : "install_title");
  $("install-form").hidden = busy;
  $("install-update-part").hidden = !updateMissing;
  $("install-progress").hidden = !busy;
  $("install-stop").hidden = !busy;
  $("install-start").hidden = busy;
  $("install-start").textContent = t(install.error ? "install_resume" : gameOld && playable ? "install_update" : "install_start");
  if (busy) {
    $("install-step").textContent = t("install_step", install.step, install.count, t("install_steps")[install.key] || "", install.percent);
    $("install-bar").value = install.percent;
  }
  const result = $("install-result");
  result.hidden = busy || !(install.error || install.done);
  result.classList.toggle("bad", !install.done);
  if (install.done) result.textContent = t("install_done");
  else if (install.error) {
    const early = ["nogame", "region", "workdir", "noupdate", "nofirmware", "badfirmware", "memory", "disk", "stopped"].includes(install.error);
    result.textContent = (t("install_errors")[install.error] || install.error) + (install.detail ? " " + install.detail : "") + (early ? "" : t("install_log"));
  }
  if (busy) $("play").disabled = true;
}

listen("install", async (event) => {
  const ended = install.running && !event.payload.running;
  install = event.payload;
  if (ended) { await refresh(); readPads(true); }
  showInstall();
});
$("install-start").addEventListener("click", async () => {
  const firmware = $("install-firmware").value, work = $("install-work").value;
  const updates = $("install-updates").value, download = $("install-updates-download").checked;
  try { localStorage.setItem("install", JSON.stringify({ firmware, work, updates, download })); } catch {}
  install = { running: true, step: 1, count: 7, key: "check", percent: 0, error: "", done: false };
  showInstall();
  try { await invoke("install_start", { firmware, work, updates: updateMissing ? updates : "", download: updateMissing && download, tools: $("install-tools").checked }); }
  catch (e) { install = { running: false, error: "", done: false }; showInstall(); message(String(e), true); }
});
$("install-stop").addEventListener("click", () => invoke("install_stop"));
for (const what of ["firmware", "updates", "work"])
  $(`install-${what}-pick`).addEventListener("click", async (e) => {
    e.preventDefault();
    const path = await invoke("install_pick", { what: what === "firmware" ? what : "folder" });
    if (path) $(`install-${what}`).value = path;
    showWorkCaution();
  });
try {
  const kept = JSON.parse(localStorage.getItem("install") || "{}");
  $("install-firmware").value = kept.firmware || "";
  $("install-work").value = kept.work || "";
  $("install-updates").value = kept.updates || "";
  $("install-updates-download").checked = kept.download !== false;
} catch {}

// --- Dev settings ---

function devValue(item) {
  return Object.prototype.hasOwnProperty.call(settings.dev, item.env) ? settings.dev[item.env] : undefined;
}

function devTicked(item) {
  if (item.type === "setting") return !!settings[item.key];
  const v = devValue(item);
  if (v === undefined) return item.def;
  return item.on === null ? v !== item.off : v === item.on;
}

function devChanged(item) {
  if (item.type === "setting") return !!settings[item.key];
  return devValue(item) !== undefined;
}

function setDev(item, value) {
  if (value === null || value === "") delete settings.dev[item.env];
  else settings.dev[item.env] = value;
}

function devChangedCount() {
  let n = 0;
  for (const cat of DEV) for (const item of cat.items) if (devChanged(item)) n++;
  if (settings.extra.trim()) n++;
  return n;
}

function showDevBadge() {
  const n = devChangedCount();
  $("dev-badge").hidden = n === 0;
  $("dev-badge").textContent = String(n);
  $("dev-badge").title = t("dev_badge_tip", n);
}

function el(tag, cls, text) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text !== undefined) e.textContent = text;
  return e;
}

// The Dev list, built from DEV in the page's language (plain text only: textContent).
function showDev() {
  const box = $("dev-list");
  box.replaceChildren();
  const l = lang();
  for (const cat of DEV) {
    const card = el("div", "card");
    card.append(el("h2", "", cat[l]));
    for (const item of cat.items) {
      const [label, help] = item[l];
      const row = el("div", "dev-item");
      row.classList.toggle("changed", devChanged(item));
      const head = el("div", "dev-head");
      let input;
      if (item.type === "choice") {
        head.append(el("span", "dev-label", label));
        input = el("select");
        for (const [value, en, fr] of item.options) {
          const o = el("option", "", l === "fr" ? fr : en);
          o.value = value;
          input.append(o);
        }
        const v = devValue(item);
        if (v !== undefined && !item.options.some(([value]) => value === v)) {
          const o = el("option", "", v);       // a value written by hand in lanceur.json
          o.value = v;
          input.append(o);
        }
        input.value = v ?? "";
        input.addEventListener("change", () => { setDev(item, input.value); afterDevChange(); });
      } else {
        const sw = el("label", "switch");
        input = el("input");
        input.type = "checkbox";
        input.setAttribute("aria-label", label);
        input.checked = devTicked(item);
        input.addEventListener("change", () => {
          if (item.type === "setting") settings[item.key] = input.checked;
          else if (input.checked === item.def) setDev(item, null);
          else setDev(item, input.checked ? item.on : item.off);
          afterDevChange();
        });
        sw.append(input, el("span", "slider"));
        const name = el("label", "dev-label", label);
        name.addEventListener("click", () => input.click());
        head.append(sw, name);
      }
      const tags = el("span", "dev-tags");
      if (item.env) tags.append(el("code", "", item.env));
      if (devChanged(item)) tags.append(el("span", "tag-changed", t("dev_changed")));
      head.append(tags);
      if (item.type === "choice") head.append(input);
      row.append(head, el("small", "", help));
      card.append(row);
    }
    box.append(card);
  }
  showDevBadge();
}

function afterDevChange() {
  showDev();
  saveNow();
}

// --- the page ---

function showAddresses(addresses, defaultIp) {
  const select = $("net-ip");
  select.replaceChildren();
  const auto = document.createElement("option");
  auto.value = "";
  auto.textContent = defaultIp ? `${t("automatic")} (${defaultIp})` : t("automatic");
  select.append(auto);
  const all = [...addresses];
  if (settings.net_ip && !all.includes(settings.net_ip)) all.push(settings.net_ip);
  for (const ip of all) {
    const o = document.createElement("option");
    o.value = ip;
    o.textContent = ip;
    select.append(o);
  }
  select.value = settings.net_ip;
}

function showButtons() {
  const one = running.includes(1), two = running.includes(2);
  $("play").disabled = !playable || one;
  $("play").textContent = one ? t("playing") : t("play");
  $("play2").hidden = !(settings.lan && settings.local_test);
  $("play2").disabled = !playable || two;
  $("stop").hidden = running.length === 0;
  $("lan-box").classList.toggle("off", !settings.lan || settings.local_test);
  $("local-test-note").hidden = !(settings.lan && settings.local_test);
}

// The frame-rate slider: its four stops, as the Rust side names them (main.rs, Settings::fps).
const FPS_STOPS = ["", "60", "144", "max"];

function showFpsHelp() {
  $("fps-help").textContent = t("fps_help")[$("fps").value] ?? "";
}

function showSettings() {
  $("pseudo").value = settings.pseudo;
  $("game-lang").value = settings.game_lang;
  $("lan").checked = settings.lan;
  $("peers").value = settings.peers;
  $("fps").value = Math.max(0, FPS_STOPS.indexOf(settings.fps || ""));
  showFpsHelp();
  for (const o of document.querySelectorAll("option[data-custom]")) o.remove();
  if (settings.window && ![...$("window").options].some((o) => o.value === settings.window)) {
    const o = document.createElement("option");      // a size written by hand in lanceur.json
    o.value = settings.window;
    o.dataset.custom = "1";
    o.textContent = `${t("window_custom")} ${settings.window.replace("x", " × ")}`;
    $("window").append(o);
  }
  $("window").value = settings.window;
  if (/^\d+x\d+$/.test(screenSize) && ![...$("res").options].some((o) => o.value === screenSize)) {
    const o = document.createElement("option");      // the size of the screen the launcher is on
    o.value = screenSize;
    o.dataset.custom = "1";
    o.textContent = `${screenSize.replace("x", " × ")} (${t("res_screen")})`;
    $("res").append(o);
  }
  if (settings.res && ![...$("res").options].some((o) => o.value === settings.res)) {
    const o = document.createElement("option");      // a size written by hand in lanceur.json
    o.value = settings.res;
    o.dataset.custom = "1";
    o.textContent = settings.res.replace("x", " × ");
    $("res").append(o);
  }
  $("res").value = settings.res;
  $("quality").value = settings.quality || "";
  $("aniso").value = settings.aniso || "";
  $("aa").value = settings.aa || "";
  $("framegen").value = settings.framegen || "";
  $("mblur").value = settings.motion_blur || "";
  $("hdr").value = settings.hdr || "";
  $("ssaa").value = settings.ssaa || "";
  $("sharpen").value = settings.sharpen || "";
  $("movies").checked = settings.movies !== false;
  $("glyphs").value = settings.glyphs || "";
  $("fps-counter").value = settings.fps_counter || "";
  showPads();
  showWheel();
  $("extra").value = settings.extra;
  showDev();
  $("playtime").textContent = settings.sessions ? t("playtime", duration(settings.seconds), settings.sessions) : "";
}

// --- the steering wheel ---
// The game's exe reads the wheels and pedals (`--wheel-watch`, port/wheel_sdl.cpp) while the page is shown; each line it
// says is a "wheel" event. A source is what that file calls one: "a<axis>:<rest>:<end>", "b<button>", "h<hat>:<bit>",
// "none", with "<VID>:<PID>/" in front when it is on another device than the wheel.
const WHEEL_CONTROLS = ["steer", "throttle", "brake", "clutch", "r1", "l1", "cross", "circle", "square", "triangle", "r2", "l2",
  "start", "select", "r3", "l3", "up", "down", "left", "right"];
const PEDALS = ["throttle", "brake", "clutch"];
let wheelDevices = new Map();   // "0EB7:0020" -> { name, wheel, defaults, axes, first, moved, buttons, hats }
let wheelWatching = false;
let learn = null;               // the control being assigned: { control, buttons, hats, axes }
let learnTimer = null;

function parseMap(text) {
  const map = {};
  for (const item of text.split(";")) {
    const eq = item.indexOf("=");
    if (eq > 0) map[item.slice(0, eq)] = item.slice(eq + 1);
  }
  return map;
}
function wheelKey() {
  if (settings && settings.wheel && settings.wheel !== "auto") return settings.wheel;
  for (const [key, d] of wheelDevices) if (d.wheel) return key;
  return "";
}
function wheelMap() {
  const key = wheelKey(), d = wheelDevices.get(key);
  return { ...(d ? parseMap(d.defaults) : {}), ...((settings.wheel_maps || {})[key] || {}) };
}
function parseSource(source) {
  if (!source || source === "none") return null;
  const slash = source.indexOf("/");
  const key = slash < 0 ? wheelKey() : source.slice(0, slash);
  const n = source.slice(slash + 2).split(":").map(Number);
  return { key, kind: source[slash + 1], index: n[0], from: n[1], to: n[2] };
}
function sourceText(source) {
  const s = parseSource(source);
  if (!s) return t("wheel_unset");
  const arrow = { 1: "↑", 2: "→", 4: "↓", 8: "←" }[s.from] || "";
  const text = s.kind === "a" ? t("wheel_axis", s.index + 1) : s.kind === "b" ? t("wheel_button", s.index + 1) : t("wheel_hat", s.index + 1, arrow);
  if (s.key === wheelKey()) return text;
  const other = wheelDevices.get(s.key);
  return `${text} (${other ? other.name : s.key})`;
}
// 0..1, as the game will read it (wheel_sdl.cpp, value()).
function sourceValue(source, steering) {
  const s = parseSource(source), d = s && wheelDevices.get(s.key), idle = steering ? 0.5 : 0;
  if (!d) return idle;
  if (s.kind === "b") return d.buttons.has(s.index) ? 1 : 0;
  if (s.kind === "h") return (d.hats[s.index] & s.from) ? 1 : 0;
  const raw = d.axes[s.index];
  if (raw === undefined) return idle;
  if (!steering && !d.moved[s.index] && Math.abs(raw) < 2000) return 0;    // an axis nobody touched yet reads 0
  return Math.min(1, Math.max(0, (raw - s.from) / (s.to - s.from)));
}

function showWheel() {
  const sel = $("wheel"), want = settings.wheel || "";
  for (const o of sel.querySelectorAll("option[data-dev]")) o.remove();
  const ids = [...wheelDevices.keys()];
  if (want && want !== "auto" && !ids.includes(want)) ids.push(want);
  for (const id of ids) {
    const o = document.createElement("option"), d = wheelDevices.get(id);
    o.value = id;
    o.dataset.dev = "1";
    o.textContent = d ? d.name : t("wheel_absent", id);
    sel.append(o);
  }
  sel.value = want;
  $("wheel-pad").value = settings.wheel_pad || "";
  $("wheel-card").hidden = $("wheel-force-card").hidden = !want;
  showForce();
  const d = wheelDevices.get(wheelKey()), map = wheelMap(), rows = $("wheel-rows");
  $("wheel-status").textContent = running.length ? t("wheel_running") : !d ? t("wheel_none")
    : t(parseSource(map.throttle) && parseSource(map.brake) ? "wheel_seen" : "wheel_pedals", d.name);
  $("wheel-reset").hidden = !d;
  rows.replaceChildren();
  if (!d) return;
  for (const control of WHEEL_CONTROLS) {
    const row = document.createElement("div"), learning = learn && learn.control === control;
    row.className = "wheel-row" + (learning ? " learning" : "");
    const cell = (tag, cls, text) => {
      const e = document.createElement(tag);
      if (cls) e.className = cls;
      e.textContent = text;
      row.append(e);
      return e;
    };
    cell("span", "name", t("wheel_controls")[control]);
    const what = learning ? t(control === "steer" ? "wheel_do_steer" : PEDALS.includes(control) ? "wheel_do_pedal" : "wheel_do_button") : sourceText(map[control]);
    const source = cell("span", "source" + (parseSource(map[control]) || learning ? "" : " missing"), what);
    source.title = what;
    if (learning) source.style.width = "auto";
    cell("span", "bar", "").append(document.createElement("i"));
    row.lastChild.firstChild.dataset.control = control;
    cell("button", "ghost", t(learning ? "wheel_cancel" : "wheel_assign")).addEventListener("click", () => learning ? endLearn() : startLearn(control));
    rows.append(row);
  }
  showWheelBars();
}
function showForce() {
  $("wheel-force").value = settings.wheel_force;
  $("wheel-invert").checked = settings.wheel_invert;
  $("wheel-force-text").textContent = forceText(settings.wheel_force);
  $("wheel-push").disabled = !wheelDevices.has(wheelKey()) || !settings.wheel_force;
}
function forceText(v) { return v > 0 ? `${v} %` : t("wheel_force_off"); }
function showWheelBars() {
  const map = wheelMap();
  for (const bar of document.querySelectorAll("#wheel-rows .bar i")) {
    const steering = bar.dataset.control === "steer", v = sourceValue(map[bar.dataset.control], steering);
    if (steering) {                                 // from the middle
      bar.style.left = `${Math.min(v, 0.5) * 100}%`;
      bar.style.width = `${Math.max(2, Math.abs(v - 0.5) * 100)}%`;
    } else {
      bar.style.width = `${v * 100}%`;
    }
  }
}

function wheelLine(line) {
  const f = line.split("\t");
  if (f[0] === "dev" && f.length >= 8) {
    wheelDevices.set(f[1], { name: f[7] || f[1], wheel: f[2] === "1", defaults: f[6], axes: [], first: [], moved: [], buttons: new Set(), hats: [] });
    showWheel();
  } else if (f[0] === "gone") {
    wheelDevices.delete(f[1]);
    endLearn();
  } else if (f[0] === "push") {
    $("wheel-push-text").textContent = f[2] ? t("wheel_push_failed", f[2]) : t("wheel_push_done");
  } else if (f[0] === "st" && f.length >= 5) {
    const d = wheelDevices.get(f[1]);
    if (!d) return;
    const list = (s) => s ? s.split(",").map(Number) : [];
    d.axes = list(f[2]);
    d.buttons = new Set(list(f[3]));
    d.hats = list(f[4]);
    d.axes.forEach((v, i) => {
      if (d.first[i] === undefined) d.first[i] = v;
      if (Math.abs(v - d.first[i]) > 600) d.moved[i] = true;
    });
    if (learn) learnFrom(f[1], d);
    showWheelBars();
  }
}

function startLearn(control) {
  learn = { control, axes: new Map(), at: new Map() };
  for (const [key, d] of wheelDevices) learn.at.set(key, { axes: [...d.axes], buttons: new Set(d.buttons), hats: [...d.hats] });
  clearInterval(learnTimer);
  learnTimer = setInterval(learnPedal, 50);         // a released pedal says nothing more: the clock ends it
  showWheel();
}
function endLearn() {
  learn = null;
  clearInterval(learnTimer);
  showWheel();
}
function learnFrom(key, d) {
  const at = learn.at.get(key), prefix = key === wheelKey() ? "" : key + "/";
  if (!at) return;
  if (learn.control === "steer") {
    d.axes.forEach((v, i) => {
      if (learn && Math.abs(v - at.axes[i]) >= 8000)
        assign("steer", `${prefix}a${i}:${v < at.axes[i] ? "-32768:32767" : "32767:-32768"}`);
    });
    return;
  }
  if (!PEDALS.includes(learn.control)) {
    for (const b of d.buttons) if (!at.buttons.has(b)) return assign(learn.control, `${prefix}b${b}`);
    for (let h = 0; h < d.hats.length; h++)
      if (d.hats[h] !== at.hats[h] && [1, 2, 4, 8].includes(d.hats[h])) return assign(learn.control, `${prefix}h${h}:${d.hats[h]}`);
    at.buttons = new Set(d.buttons);                // one held before the click counts once pressed again
    at.hats = [...d.hats];
  }
  // An axis (a pedal, an analogue paddle): where it starts, how far it goes. It starts at the first value that moves: one
  // nobody touched reads 0 until then.
  const steer = parseSource(wheelMap().steer);
  d.axes.forEach((v, i) => {
    if (steer && steer.kind === "a" && steer.key === key && steer.index === i) return;
    const id = `${prefix}a${i}`;
    let a = learn.axes.get(id);
    if (!a) {
      if (Math.abs(v - at.axes[i]) < 600) return;
      a = { start: v, far: v };
      learn.axes.set(id, a);
    }
    if (Math.abs(v - a.start) > Math.abs(a.far - a.start)) { if (!a.back) a.far = v; }
    if (Math.abs(a.far - a.start) >= 12000 && (v - a.start) / (a.far - a.start) < 0.2) a.back = true;
    a.now = v;
    a.since = Date.now();
  });
}
function learnPedal() {
  if (!learn) return;
  for (const [id, a] of learn.axes) {
    if (!a.back || Date.now() - a.since < 300) continue;
    const snap = (v) => v > 31000 ? 32767 : v < -31000 ? -32768 : v;
    return assign(learn.control, `${id}:${snap(a.now)}:${snap(a.far)}`);
  }
}
function assign(control, source) {
  const key = wheelKey(), map = wheelMap();
  const own = settings.wheel_maps[key] = settings.wheel_maps[key] || {};
  // The same button, or the same half of an axis, does one thing.
  const same = (x, y) => x && y && x.key === y.key && x.kind === y.kind && x.index === y.index &&
    (x.kind === "b" || (x.kind === "h" ? x.from === y.from : Math.sign(x.to - x.from) === Math.sign(y.to - y.from)));
  for (const other of WHEEL_CONTROLS)
    if (other !== control && same(parseSource(map[other]), parseSource(source))) own[other] = "none";
  own[control] = source;
  endLearn();
  saveNow();
}

async function watchWheel(on) {
  if (on === wheelWatching) return;
  wheelWatching = on;
  if (on) {
    wheelDevices = new Map();
    await invoke("wheel_watch").catch(() => { wheelWatching = false; });
    if (settings) showWheel();
  } else {
    if (learn) endLearn();
    await invoke("wheel_unwatch").catch(() => {});
  }
}
// While its page is shown and no game has the wheel.
function watchWheelPage() {
  watchWheel(!!settings && !running.length && !document.querySelector('[data-page="wheel"]').hidden);
}
listen("wheel", (event) => { if (wheelWatching && settings) wheelLine(event.payload); });

// The "Controller" list: the fixed entries (all, Xbox-type controllers 1-4) named after the controllers
// plugged in, then one entry per controller XInput does not see (PlayStation, Switch...: "s1".."s4"), as the
// game itself lists them (command "pads": MotorStormApocalypse.exe --list-pads).
let pads = null;                 // the last list (null: not read yet)
let padsBusy = false, padsAt = 0;
function showPads() {
  const sel = $("pad");
  for (const o of sel.querySelectorAll("option[data-pad]")) o.remove();
  for (let n = 1; n <= 4; n++) {
    const o = sel.querySelector(`option[value="${n}"]`);
    const p = pads && pads.find((x) => x.id === String(n));
    o.textContent = p && p.name ? t("pad_x_named", n, p.name) : t("pad_" + n);
  }
  const count = {};
  for (const p of (pads || []).filter((x) => x.kind === "sdl")) {
    let name = p.name || t("pad_sdl_unknown", p.id.slice(1));
    count[name] = (count[name] || 0) + 1;
    if (count[name] > 1) name += ` (${count[name]})`;
    const o = document.createElement("option");
    o.value = p.id;
    o.dataset.pad = "1";
    o.textContent = t("pad_only", name);
    sel.append(o);
  }
  const want = settings.pad || "";
  if (want.startsWith("s") && ![...sel.options].some((o) => o.value === want)) {
    const o = document.createElement("option");      // chosen before, not plugged in now
    o.value = want;
    o.dataset.pad = "1";
    o.textContent = t("pad_absent", t("pad_sdl_unknown", want.slice(1)));
    sel.append(o);
  }
  sel.value = want;
}
async function readPads(force = false) {
  if (padsBusy || (!force && Date.now() - padsAt < 3000)) return;
  padsBusy = true;
  try {
    pads = await invoke("pads");
    padsAt = Date.now();
    if (settings) showPads();
  } catch (e) {
    // "running": a game started from here has the controllers; the list stays as it was.
  } finally {
    padsBusy = false;
  }
}

async function refresh() {
  const s = await invoke("state");
  settings = s.settings;
  settings.dev = settings.dev || {};
  settings.wheel_maps = settings.wheel_maps || {};
  running = s.running;
  playable = s.playable;
  checks = s.checks;
  screenSize = s.screen || "";
  showLanguage();
  $("launcher-version").textContent = s.launcher_version;
  showUpdate();
  gameOld = s.game_old;
  gameVersion = s.game_version;
  updateMissing = s.update_missing;
  showGameOld();
  $("folder").textContent = s.folder;
  gameFolder = s.folder;
  showWorkCaution();
  showChecks();
  showSettings();
  showAddresses(s.addresses, s.default_ip);
  showButtons();
  message(playable ? "" : t("missing"), !playable);
  install = await invoke("install_state");
  showInstall();
}

function readPage() {
  settings.lang = $("lang").value;
  settings.pseudo = $("pseudo").value.trim();
  settings.game_lang = $("game-lang").value;
  settings.lan = $("lan").checked;
  settings.net_ip = $("net-ip").value;
  settings.peers = $("peers").value.trim();
  settings.fps = FPS_STOPS[$("fps").value] ?? "";
  settings.window = $("window").value;
  settings.res = $("res").value;
  settings.quality = $("quality").value;
  settings.aniso = $("aniso").value;
  settings.aa = $("aa").value;
  settings.framegen = $("framegen").value;
  settings.motion_blur = $("mblur").value;
  settings.hdr = $("hdr").value;
  settings.ssaa = $("ssaa").value;
  settings.sharpen = $("sharpen").value;
  settings.movies = $("movies").checked;
  settings.glyphs = $("glyphs").value;
  settings.fps_counter = $("fps-counter").value;
  settings.pad = $("pad").value;
  settings.wheel = $("wheel").value;
  settings.wheel_pad = $("wheel-pad").value;
  settings.wheel_force = Number($("wheel-force").value);
  settings.wheel_invert = $("wheel-invert").checked;
  settings.extra = $("extra").value;
  // settings.dev and settings.local_test are kept up to date by the Dev section itself.
}

async function saveNow() {
  clearTimeout(saveTimer);
  saveTimer = null;
  readPage();
  showButtons();
  showDevBadge();
  try {
    await invoke("save", { settings });
    $("pseudo").classList.remove("invalid");
    if (playable) message("");
    return true;
  } catch (e) {
    // The Rust side starts the message about the name with the field's label in either language.
    $("pseudo").classList.toggle("invalid", /^(Player name|Pseudo)/.test(String(e)));
    message(String(e), true);
    return false;
  }
}

function saveSoon() {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(saveNow, 400);
}

async function play(instance) {
  if (!(await saveNow())) return;
  try {
    await invoke("play", { instance });
    running = [...new Set([...running, instance])];
    wheelWatching = false;                          // the Rust side ended it: the wheel is the game's now
    showWheel();
    showButtons();
    message(instance === 1 ? t("starting") : t("starting2", settings.pseudo.slice(0, 15) + "2"));
  } catch (e) {
    message(String(e), true);
  }
}

for (const id of ["pseudo", "peers", "extra"]) $(id).addEventListener("input", saveSoon);
$("fps").addEventListener("input", showFpsHelp);
for (const id of ["game-lang", "lan", "net-ip", "window", "res", "fps", "quality", "aniso", "aa", "mblur", "hdr", "framegen", "ssaa", "sharpen", "movies", "glyphs", "fps-counter", "pad", "wheel", "wheel-pad", "wheel-force", "wheel-invert"])
  $(id).addEventListener("change", saveNow);
$("wheel").addEventListener("change", () => { if (learn) endLearn(); else showWheel(); readPads(true); });
$("wheel-force").addEventListener("input", () => { $("wheel-force-text").textContent = forceText(Number($("wheel-force").value)); });
$("wheel-force").addEventListener("change", () => showForce());
$("wheel-push").addEventListener("click", () => {
  $("wheel-push-text").textContent = "";
  invoke("wheel_push", { device: wheelKey(), percent: settings.wheel_force, invert: settings.wheel_invert }).catch((e) => message(String(e), true));
});
$("wheel-reset").addEventListener("click", () => { delete settings.wheel_maps[wheelKey()]; showWheel(); saveNow(); });
// The language: saved like any setting, then the whole page is shown again (the Rust side
// answers in the new language too).
$("lang").addEventListener("change", async () => {
  if (await saveNow()) await refresh();
  else { showLanguage(); showFpsHelp(); showChecks(); showDev(); }   // not saved (e.g. a name to correct): the page changes all the same
});
$("dev-reset").addEventListener("click", () => {
  settings.dev = {};
  settings.local_test = false;
  settings.extra = "";
  $("extra").value = "";
  afterDevChange();
});
for (const b of document.querySelectorAll("[data-go]")) b.addEventListener("click", () => go(b.dataset.go));
$("message").addEventListener("click", () => { if (!playable) go("files"); });
$("play").addEventListener("click", () => play(1));
$("play2").addEventListener("click", () => play(2));
$("stop").addEventListener("click", async () => {
  for (const instance of running) await invoke("stop", { instance }).catch((e) => message(String(e), true));
});
for (const b of document.querySelectorAll("[data-open]"))
  b.addEventListener("click", () => invoke("open", { what: b.dataset.open }).catch((e) => message(String(e), true)));

// The controllers are read again when the player comes back to the launcher or to the list.
window.addEventListener("focus", () => readPads());
$("pad").addEventListener("pointerenter", () => readPads());

listen("partie", async (event) => {
  const { instance, seconds, code } = event.payload;
  await refresh();
  readPads(true);
  watchWheelPage();
  const game = instance > 1 ? instance + " " : "";
  const clean = code === 0 || code === null;
  message(clean ? t("ended", game, duration(seconds)) : t("stopped", game, duration(seconds), code), !clean);
});

// A newer version: the latest published release (its tag, "v0.7.2") against this launcher's; the sources may be ahead
// of it. Asked once, the notice opens the release's page (command "open", "maj"). No network, no answer: no notice.
const LATEST_RELEASE = "https://api.github.com/repos/nynjardin/motorstorm-apocalypse-recomp/releases/latest";
let latest = "";
// The game in the folder was made by an older version than this launcher (state: game_old): a new Launcher.exe alone does not
// bring the game's own fixes, only "Install again" does.
function showGameOld() {
  const show = gameOld && playable;
  $("game-alert").hidden = !show;
  if (show) {
    $("game-alert").textContent = t("game_old");
    $("game-alert").title = t("game_old_tip", gameVersion, $("launcher-version").textContent);
  }
}
function newer(a, b) {       // "0.10.0" over "0.9.3"
  const x = a.split(".").map(Number), y = b.split(".").map(Number);
  for (let i = 0; i < 3; i++) if ((x[i] || 0) !== (y[i] || 0)) return (x[i] || 0) > (y[i] || 0);
  return false;
}
function showUpdate() {
  const mine = $("launcher-version").textContent;
  const show = !!latest && !!mine && newer(latest, mine);
  $("update-alert").hidden = !show;
  if (show) {
    $("update-alert").textContent = t("update", latest);
    $("update-alert").title = t("update_tip", latest, mine);
  }
}
$("update-alert").addEventListener("click", () => invoke("open", { what: "maj" }).catch((e) => message(String(e), true)));
fetch(LATEST_RELEASE, { cache: "no-store" })
  .then((r) => (r.ok ? r.text() : ""))
  .then((text) => {
    latest = (/"tag_name"\s*:\s*"v?(\d+\.\d+\.\d+)"/.exec(text) || [])[1] || "";
    showUpdate();
  })
  .catch(() => {});

// The background: the game's own picture (PS3_GAME\PIC1.PNG), under a dark veil; plain without it.
invoke("game_background")
  .then(async (bytes) => {
    const url = URL.createObjectURL(new Blob([bytes], { type: "image/png" }));
    const picture = new Image();        // decoded first: the fade then shows a ready picture
    picture.src = url;
    await picture.decode();
    document.body.style.setProperty("--backdrop", `url(${url})`);
    document.body.classList.add("backdrop");
  })
  .catch(() => {});

// The logo: the game's own emblem (PS3_GAME\ICON0.PNG, read from the game folder); "MS" without it.
invoke("game_picture")
  .then((bytes) => {
    const logo = document.querySelector(".logo");
    logo.style.backgroundImage = `url(${URL.createObjectURL(new Blob([bytes], { type: "image/png" }))})`;
    logo.textContent = "";
    logo.classList.add("picture");
  })
  .catch(() => {});

document.addEventListener("contextmenu", (e) => e.preventDefault());
let firstPage = "player";
try { firstPage = sessionStorage.getItem("page") || firstPage; } catch {}
go(firstPage);
refresh()
  .then(() => { if (!playable) go("files"); else watchWheelPage(); readPads(true); })
  .catch((e) => message(String(e), true));
