//! Persistent storage for thumbnail preparation policy.

use std::{
    fs,
    io::{self, Read, Write},
    path::Path,
};

const MAX_STATE_BYTES: u64 = 1024 * 1024;

pub fn load(path: &Path) -> io::Result<Option<String>> {
    let file = match fs::File::open(path) {
        Ok(file) => file,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(error) => return Err(error),
    };
    if file.metadata()?.len() > MAX_STATE_BYTES {
        return Err(io::ErrorKind::InvalidData.into());
    }
    let mut bytes = Vec::new();
    file.take(MAX_STATE_BYTES + 1).read_to_end(&mut bytes)?;
    if bytes.len() as u64 > MAX_STATE_BYTES {
        return Err(io::ErrorKind::InvalidData.into());
    }
    String::from_utf8(bytes)
        .map(Some)
        .map_err(|_| io::ErrorKind::InvalidData.into())
}

pub fn save(path: &Path, json: &str) -> io::Result<()> {
    if path.file_name().is_none() || json.len() as u64 > MAX_STATE_BYTES {
        return Err(io::ErrorKind::InvalidInput.into());
    }
    let parent = crate::recent::save_parent(path);
    let parent_existed = parent.exists();
    fs::create_dir_all(parent)?;
    #[cfg(unix)]
    if !parent_existed {
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(parent, fs::Permissions::from_mode(0o700))?;
    }
    #[cfg(not(unix))]
    let _ = parent_existed;
    let target = crate::recent::save_target(path)?;
    match fs::metadata(&target) {
        Ok(metadata) if metadata.is_file() => {
            fs::OpenOptions::new().write(true).open(&target)?;
        }
        Ok(_) => return Err(io::ErrorKind::InvalidInput.into()),
        Err(error) if error.kind() == io::ErrorKind::NotFound => {}
        Err(error) => return Err(error),
    }
    let mut file = tempfile::NamedTempFile::new_in(crate::recent::save_parent(&target))?;
    file.write_all(json.as_bytes())?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        file.as_file()
            .set_permissions(fs::Permissions::from_mode(0o600))?;
    }
    file.persist(target).map_err(|error| error.error)?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    #[test]
    fn storage_round_trips_and_limits_input() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("private/state.json");
        assert!(load(&path).unwrap().is_none());
        save(&path, "{} ").unwrap();
        assert_eq!(load(&path).unwrap().as_deref(), Some("{} "));
        fs::write(&path, vec![b' '; 1024 * 1024 + 1]).unwrap();
        assert!(load(&path).is_err());
    }

    #[cfg(unix)]
    #[test]
    fn storage_preserves_symlink_and_restricts_permissions() {
        use std::os::unix::fs::{PermissionsExt, symlink};
        let dir = tempfile::tempdir().unwrap();
        let private = dir.path().join("private");
        let target = private.join("target.json");
        save(&target, "first").unwrap();
        let link = private.join("link.json");
        symlink("target.json", &link).unwrap();
        save(&link, "second").unwrap();
        assert!(
            fs::symlink_metadata(&link)
                .unwrap()
                .file_type()
                .is_symlink()
        );
        assert_eq!(fs::read_to_string(target).unwrap(), "second");
        assert_eq!(
            fs::metadata(private).unwrap().permissions().mode() & 0o777,
            0o700
        );
        assert_eq!(
            fs::metadata(link).unwrap().permissions().mode() & 0o777,
            0o600
        );
    }
}
