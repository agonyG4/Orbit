//! Per-executable Windows launch options (Proton version, launch arguments,
//! FPS limit, wrappers, extra environment), stored next to the global gaming
//! configuration and layered on top of it when a Windows program is launched.
use super::{
    WindowsProtonConfig, expand_home, is_executable_file, parse_argv_tokens, steam_root,
    xdg_config_home,
};
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};

/// `proton` value that selects the system Wine instead of a Proton build.
pub const WINE_SELECTION: &str = "wine";
const MAX_FPS_LIMIT: u32 = 1000;

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct WindowsExeProfile {
    /// Empty = global default, `wine` = system Wine, otherwise a Proton
    /// directory name (see [`list_proton_versions`]) or an absolute path.
    pub proton: String,
    /// Arguments passed to the executable itself.
    pub launch_args: String,
    /// Frame cap in FPS, 0 = unlimited.
    pub fps_limit: u32,
    /// `None` inherits the global setting.
    pub gamemode: Option<bool>,
    pub mangohud: Option<bool>,
    pub gamescope: Option<bool>,
    /// `KEY=VALUE` pairs appended after the global custom environment.
    pub custom_env: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct ProtonVersion {
    pub name: String,
    pub path: String,
}

impl WindowsExeProfile {
    pub fn normalized(mut self) -> Result<Self, String> {
        self.proton = self.proton.trim().to_string();
        self.launch_args = self.launch_args.trim().to_string();
        self.custom_env = self.custom_env.trim().to_string();
        self.fps_limit = self.fps_limit.min(MAX_FPS_LIMIT);
        parse_argv_tokens(&self.launch_args)
            .map_err(|error| format!("invalid launch arguments: {error}"))?;
        for token in parse_argv_tokens(&self.custom_env)
            .map_err(|error| format!("invalid environment: {error}"))?
        {
            if token.split_once('=').is_none_or(|(key, _)| key.is_empty()) {
                return Err(format!("invalid environment entry `{token}`, use KEY=VALUE"));
            }
        }
        Ok(self)
    }

    pub fn is_default(&self) -> bool {
        *self == Self::default()
    }

    pub fn launch_arguments(&self) -> Result<Vec<String>, String> {
        parse_argv_tokens(&self.launch_args)
            .map_err(|error| format!("invalid launch arguments: {error}"))
    }

    /// Overrides the wrapper toggles and extends the custom environment.
    pub fn apply_to_profile(&self, profile: &mut WindowsProtonConfig) {
        if let Some(value) = self.gamemode {
            profile.gamemode = value;
        }
        if let Some(value) = self.mangohud {
            profile.mangohud = value;
        }
        if let Some(value) = self.gamescope {
            profile.gamescope = value;
        }
        if !self.custom_env.is_empty() {
            profile.custom_env = format!("{} {}", profile.custom_env, self.custom_env)
                .trim()
                .to_string();
        }
    }

    /// Translates the FPS cap into the knobs the common runtimes honour:
    /// DXVK reads `DXVK_FRAME_RATE`, MangoHud reads `fps_limit`.
    pub fn apply_to_environment(
        &self,
        environment: &mut BTreeMap<String, String>,
        mangohud: bool,
    ) {
        if self.fps_limit == 0 {
            return;
        }
        let limit = self.fps_limit.to_string();
        environment.insert("DXVK_FRAME_RATE".into(), limit.clone());
        if mangohud {
            let entry = format!("fps_limit={limit}");
            let merged = match environment.get("MANGOHUD_CONFIG") {
                Some(existing) if !existing.is_empty() => format!("{existing},{entry}"),
                _ => entry,
            };
            environment.insert("MANGOHUD_CONFIG".into(), merged);
        }
    }
}

pub fn exe_profiles_path() -> PathBuf {
    xdg_config_home().join("AstreaOS/gaming/exe-profiles.json")
}

/// Profiles are keyed by the canonical path so symlinks and relative spellings
/// of one executable share a single entry.
pub fn profile_key(path: &Path) -> String {
    let expanded = PathBuf::from(expand_home(&path.to_string_lossy()));
    expanded
        .canonicalize()
        .unwrap_or(expanded)
        .to_string_lossy()
        .into_owned()
}

fn read_store(store: &Path) -> BTreeMap<String, WindowsExeProfile> {
    let Ok(text) = fs::read_to_string(store) else {
        return BTreeMap::new();
    };
    let Ok(value) = serde_json::from_str::<serde_json::Value>(&text) else {
        return BTreeMap::new();
    };
    let Some(profiles) = value.get("profiles").and_then(serde_json::Value::as_object) else {
        return BTreeMap::new();
    };
    profiles
        .iter()
        .filter_map(|(key, raw)| {
            let profile = serde_json::from_value::<WindowsExeProfile>(raw.clone()).ok()?;
            Some((key.clone(), profile))
        })
        .collect()
}

fn write_store(
    store: &Path,
    profiles: &BTreeMap<String, WindowsExeProfile>,
) -> Result<(), String> {
    if let Some(parent) = store.parent() {
        fs::create_dir_all(parent).map_err(|error| format!("create {}: {error}", parent.display()))?;
    }
    let text = serde_json::to_string_pretty(&serde_json::json!({
        "version": 1,
        "profiles": profiles,
    }))
    .map_err(|error| error.to_string())?;
    let temporary = store.with_extension(format!("json.tmp{}", std::process::id()));
    fs::write(&temporary, text).map_err(|error| format!("write {}: {error}", temporary.display()))?;
    fs::rename(&temporary, store).map_err(|error| {
        let _ = fs::remove_file(&temporary);
        format!("replace {}: {error}", store.display())
    })
}

pub fn load_profile_from(store: &Path, target: &Path) -> WindowsExeProfile {
    read_store(store)
        .remove(&profile_key(target))
        .unwrap_or_default()
}

pub fn save_profile_to(
    store: &Path,
    target: &Path,
    profile: WindowsExeProfile,
) -> Result<(), String> {
    let profile = profile.normalized()?;
    let mut profiles = read_store(store);
    let key = profile_key(target);
    if profile.is_default() {
        if profiles.remove(&key).is_none() {
            return Ok(());
        }
    } else {
        profiles.insert(key, profile);
    }
    write_store(store, &profiles)
}

pub fn load_exe_profile(target: &Path) -> WindowsExeProfile {
    load_profile_from(&exe_profiles_path(), target)
}

pub fn save_exe_profile(target: &Path, profile: WindowsExeProfile) -> Result<(), String> {
    save_profile_to(&exe_profiles_path(), target, profile)
}

fn proton_roots() -> Vec<PathBuf> {
    let steam = steam_root();
    vec![
        steam.join("compatibilitytools.d"),
        steam.join("steamapps/common"),
        PathBuf::from("/usr/share/steam/compatibilitytools.d"),
    ]
}

/// Every installed Proton build (Steam compatibility tools, Steam's own
/// Proton releases and system packages), newest names first.
pub fn list_proton_versions() -> Vec<ProtonVersion> {
    let mut seen = BTreeSet::new();
    let mut versions = Vec::new();
    for root in proton_roots() {
        let Ok(entries) = fs::read_dir(&root) else {
            continue;
        };
        let steam_common = root.ends_with("steamapps/common");
        let mut found = entries
            .flatten()
            .filter_map(|entry| {
                let name = entry.file_name().to_string_lossy().into_owned();
                if steam_common && !name.starts_with("Proton") {
                    return None;
                }
                let directory = entry.path();
                if !is_executable_file(&directory.join("proton")) {
                    return None;
                }
                let canonical = directory.canonicalize().unwrap_or_else(|_| directory.clone());
                seen.insert(canonical).then_some(ProtonVersion {
                    name,
                    path: directory.to_string_lossy().into_owned(),
                })
            })
            .collect::<Vec<_>>();
        found.sort_by(|left, right| right.name.cmp(&left.name));
        versions.extend(found);
    }
    versions
}

/// Maps a stored selection to the Proton directory handed to UMU.
/// `Ok(None)` means "use the default build".
pub fn resolve_proton_selection(selection: &str) -> Result<Option<PathBuf>, String> {
    let selection = selection.trim();
    if selection.is_empty() || selection == WINE_SELECTION {
        return Ok(None);
    }
    let direct = PathBuf::from(expand_home(selection));
    if direct.is_absolute() {
        return if is_executable_file(&direct.join("proton")) {
            Ok(Some(direct))
        } else {
            Err(format!("Proton build not found: {}", direct.display()))
        };
    }
    list_proton_versions()
        .into_iter()
        .find(|version| version.name == selection)
        .map(|version| Some(PathBuf::from(version.path)))
        .ok_or_else(|| format!("Proton build not installed: {selection}"))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn scratch(name: &str) -> PathBuf {
        let path = std::env::temp_dir().join(format!("astrea-exe-profile-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&path);
        fs::create_dir_all(&path).unwrap();
        path
    }

    #[test]
    fn profiles_round_trip_per_canonical_path_and_default_removes_entry() {
        let root = scratch("roundtrip");
        let store = root.join("exe-profiles.json");
        let game = root.join("game.exe");
        fs::write(&game, b"MZ").unwrap();
        let alias = root.join("link.exe");
        std::os::unix::fs::symlink(&game, &alias).unwrap();
        let profile = WindowsExeProfile {
            proton: "GE-Proton11-12-x86_64".into(),
            launch_args: " -windowed  -w 1280 ".into(),
            fps_limit: 4000,
            gamemode: Some(false),
            ..Default::default()
        };
        save_profile_to(&store, &game, profile).unwrap();
        let loaded = load_profile_from(&store, &alias);
        assert_eq!(loaded.launch_args, "-windowed  -w 1280");
        assert_eq!(loaded.fps_limit, MAX_FPS_LIMIT);
        assert_eq!(loaded.gamemode, Some(false));
        assert_eq!(loaded.mangohud, None);
        save_profile_to(&store, &game, WindowsExeProfile::default()).unwrap();
        assert!(load_profile_from(&store, &game).is_default());
        assert!(read_store(&store).is_empty());
    }

    #[test]
    fn rejects_unparseable_arguments_and_malformed_environment() {
        let bad_args = WindowsExeProfile { launch_args: "\"open".into(), ..Default::default() };
        assert!(bad_args.normalized().is_err());
        let bad_env = WindowsExeProfile { custom_env: "NOEQUALS".into(), ..Default::default() };
        assert!(bad_env.normalized().is_err());
        let good = WindowsExeProfile { custom_env: "A=1 B=\"x y\"".into(), ..Default::default() };
        assert!(good.normalized().is_ok());
    }

    #[test]
    fn overrides_only_what_the_profile_sets() {
        let mut global = WindowsProtonConfig { gamemode: true, mangohud: false, custom_env: "A=1".into(), ..Default::default() };
        let profile = WindowsExeProfile { mangohud: Some(true), custom_env: "B=2".into(), ..Default::default() };
        profile.apply_to_profile(&mut global);
        assert!(global.gamemode && global.mangohud && !global.gamescope);
        assert_eq!(global.custom_env, "A=1 B=2");
    }

    #[test]
    fn fps_limit_feeds_dxvk_and_mangohud_without_clobbering_user_config() {
        let profile = WindowsExeProfile { fps_limit: 60, ..Default::default() };
        let mut environment = BTreeMap::from([("MANGOHUD_CONFIG".to_string(), "cpu_stats".to_string())]);
        profile.apply_to_environment(&mut environment, true);
        assert_eq!(environment["DXVK_FRAME_RATE"], "60");
        assert_eq!(environment["MANGOHUD_CONFIG"], "cpu_stats,fps_limit=60");
        let mut plain = BTreeMap::new();
        profile.apply_to_environment(&mut plain, false);
        assert!(!plain.contains_key("MANGOHUD_CONFIG"));
        WindowsExeProfile::default().apply_to_environment(&mut plain, true);
        assert_eq!(plain.len(), 1);
    }

    #[test]
    fn proton_selection_distinguishes_default_wine_and_missing_builds() {
        assert_eq!(resolve_proton_selection("").unwrap(), None);
        assert_eq!(resolve_proton_selection("wine").unwrap(), None);
        assert!(resolve_proton_selection("/definitely/missing").is_err());
        assert!(resolve_proton_selection("Proton-Not-Installed-Xyz").is_err());
    }
}
