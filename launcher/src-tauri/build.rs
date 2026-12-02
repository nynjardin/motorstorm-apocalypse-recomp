fn main() {
    // The exe's icon in Explorer: the game's own (icons\game.ico, made from the player's ICON0.PNG
    // by scripts\make_game_icon.ps1, never in Git) when it is there, else ours (icons\icon.ico).
    // LAUNCHER_PUBLIC=1 (build_public.bat): always ours, for an exe that is given to others
    // (the game's emblem must not leave the player's machine).
    println!("cargo:rerun-if-changed=icons/game.ico");
    println!("cargo:rerun-if-env-changed=LAUNCHER_PUBLIC");
    let public = std::env::var("LAUNCHER_PUBLIC").map(|v| v == "1").unwrap_or(false);
    let mut attributes = tauri_build::Attributes::new();
    if !public && std::path::Path::new("icons/game.ico").exists() {
        attributes = attributes.windows_attributes(tauri_build::WindowsAttributes::new().window_icon_path("icons/game.ico"));
    }
    tauri_build::try_build(attributes).expect("tauri-build");
}
