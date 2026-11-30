// macOS: the FNIRSI IAP volume from `diskutil list -plist` and
// `diskutil info -plist` (as scripts/flash_macos.py does); the raw device is
// /dev/rdiskN, which bypasses the macOS FAT driver and its "._" sidecars.
use super::{is_iap, IapVolume};
use crate::IAP_MAX_BYTES;
use plist::{Dictionary, Value};
use std::collections::HashMap;

fn parse(bytes: &[u8]) -> Result<Dictionary, String> {
    Value::from_reader(std::io::Cursor::new(bytes))
        .map_err(|e| format!("diskutil output is not a plist: {e}"))?
        .into_dictionary()
        .ok_or_else(|| "diskutil output is not a dictionary".into())
}

fn size_of(d: &Dictionary, keys: &[&str]) -> Option<u64> {
    keys.iter().find_map(|k| d.get(k).and_then(Value::as_unsigned_integer).filter(|s| *s > 0))
}

/// Identifiers from `diskutil list -plist` worth a `diskutil info` call: every
/// disk and partition, except those `AllDisksAndPartitions` already shows to
/// be larger than an IAP volume.
pub fn candidates(list_plist: &[u8]) -> Result<Vec<String>, String> {
    let d = parse(list_plist)?;
    let mut sizes = HashMap::new();
    for disk in d.get("AllDisksAndPartitions").and_then(Value::as_array).into_iter().flatten() {
        let Some(disk) = disk.as_dictionary() else { continue };
        let parts = disk.get("Partitions").and_then(Value::as_array).into_iter().flatten();
        for e in std::iter::once(disk).chain(parts.filter_map(Value::as_dictionary)) {
            if let (Some(id), Some(size)) =
                (e.get("DeviceIdentifier").and_then(Value::as_string), size_of(e, &["Size"]))
            {
                sizes.insert(id.to_string(), size);
            }
        }
    }
    Ok(d.get("AllDisks")
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
        .filter_map(Value::as_string)
        .filter(|id| sizes.get(*id).is_none_or(|s| *s <= IAP_MAX_BYTES))
        .map(str::to_string)
        .collect())
}

/// The IAP volume described by `diskutil info -plist <id>`, if it is one: an
/// external USB device whose volume is labelled "FNIRSI IAP", at most 4 MB.
pub fn iap_from_info(info_plist: &[u8]) -> Result<Option<IapVolume>, String> {
    let d = parse(info_plist)?;
    let text = |k: &str| d.get(k).and_then(Value::as_string).unwrap_or("").trim().to_string();
    let flag = |k: &str| d.get(k).and_then(Value::as_boolean);
    let id = text("DeviceIdentifier");
    let label = text("VolumeName");
    let size = size_of(&d, &["TotalSize", "Size"]).unwrap_or(0);
    let usb = text("BusProtocol") == "USB";
    let internal = flag("Internal").unwrap_or(true);
    let valid_id = id.starts_with("disk") && id[4..].chars().all(|c| c.is_ascii_alphanumeric());
    if !valid_id || internal || !usb || !is_iap(&label, size) {
        return Ok(None);
    }
    let mount = text("MountPoint");
    Ok(Some(IapVolume {
        device: format!("/dev/r{id}"),
        id,
        size,
        label,
        mount_point: (!mount.is_empty()).then_some(mount),
    }))
}

#[cfg(target_os = "macos")]
fn diskutil(args: &[&str]) -> Result<Vec<u8>, String> {
    let out = std::process::Command::new("/usr/sbin/diskutil")
        .args(args)
        .output()
        .map_err(|e| format!("cannot run diskutil: {e}"))?;
    if !out.status.success() {
        return Err(format!("diskutil {} failed: {}", args.join(" "), String::from_utf8_lossy(&out.stderr).trim()));
    }
    Ok(out.stdout)
}

/// Every attached FNIRSI IAP volume.
#[cfg(target_os = "macos")]
pub fn find() -> Result<Vec<IapVolume>, String> {
    let mut found = Vec::new();
    for id in candidates(&diskutil(&["list", "-plist"])?)? {
        // A disk can vanish between the two calls; skip it then.
        let Ok(info) = diskutil(&["info", "-plist", &id]) else { continue };
        found.extend(iap_from_info(&info)?);
    }
    Ok(found)
}

/// `diskutil unmountDisk force <id>`: the raw device of a mounted disk is busy.
#[cfg(target_os = "macos")]
pub fn unmount(v: &IapVolume) -> Result<(), String> {
    diskutil(&["unmountDisk", "force", &v.id]).map(|_| ())
}

#[cfg(test)]
mod tests {
    use super::*;

    const LIST: &str = r#"<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>AllDisks</key>
	<array>
		<string>disk0</string>
		<string>disk0s1</string>
		<string>disk3</string>
		<string>disk4</string>
		<string>disk5</string>
		<string>disk5s1</string>
	</array>
	<key>AllDisksAndPartitions</key>
	<array>
		<dict>
			<key>Content</key><string>GUID_partition_scheme</string>
			<key>DeviceIdentifier</key><string>disk0</string>
			<key>Partitions</key>
			<array>
				<dict>
					<key>Content</key><string>Apple_APFS</string>
					<key>DeviceIdentifier</key><string>disk0s1</string>
					<key>Size</key><integer>994662584320</integer>
				</dict>
			</array>
			<key>Size</key><integer>1000555581440</integer>
		</dict>
		<dict>
			<key>Content</key><string></string>
			<key>DeviceIdentifier</key><string>disk4</string>
			<key>MountPoint</key><string>/Volumes/FNIRSI IAP</string>
			<key>Size</key><integer>1048576</integer>
			<key>VolumeName</key><string>FNIRSI IAP</string>
		</dict>
		<dict>
			<key>Content</key><string>FDisk_partition_scheme</string>
			<key>DeviceIdentifier</key><string>disk5</string>
			<key>Partitions</key>
			<array>
				<dict>
					<key>Content</key><string>DOS_FAT_12</string>
					<key>DeviceIdentifier</key><string>disk5s1</string>
					<key>Size</key><integer>8380416</integer>
					<key>VolumeName</key><string>NO NAME</string>
				</dict>
			</array>
			<key>Size</key><integer>8388608</integer>
		</dict>
	</array>
</dict>
</plist>"#;

    fn info(id: &str, name: &str, size: u64, bus: &str, internal: bool) -> String {
        format!(
            r#"<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>BusProtocol</key><string>{bus}</string>
	<key>DeviceIdentifier</key><string>{id}</string>
	<key>DeviceNode</key><string>/dev/{id}</string>
	<key>FilesystemType</key><string>msdos</string>
	<key>Internal</key><{internal}/>
	<key>MountPoint</key><string></string>
	<key>Size</key><integer>{size}</integer>
	<key>TotalSize</key><integer>{size}</integer>
	<key>VolumeName</key><string>{name}</string>
	<key>WritableMedia</key><true/>
</dict>
</plist>"#
        )
    }

    #[test]
    fn candidates_skip_big_disks() {
        // disk3 has no size in AllDisksAndPartitions: kept, info decides.
        assert_eq!(candidates(LIST.as_bytes()).unwrap(), ["disk3", "disk4"]);
        assert!(candidates(b"not a plist").is_err());
    }

    #[test]
    fn info_accepts_only_the_iap_volume() {
        let v = iap_from_info(info("disk4", "FNIRSI IAP", 1_048_576, "USB", false).as_bytes()).unwrap().unwrap();
        assert_eq!(v.device, "/dev/rdisk4");
        assert_eq!(v.id, "disk4");
        assert_eq!(v.size, 1_048_576);
        assert_eq!(v.mount_point, None);
        let lower = iap_from_info(info("disk4s1", "fnirsi iap", 1_048_576, "USB", false).as_bytes()).unwrap();
        assert_eq!(lower.unwrap().device, "/dev/rdisk4s1");
        for refused in [
            info("disk4", "NO NAME", 1_048_576, "USB", false),
            info("disk4", "FNIRSI IAP", 8_388_608, "USB", false),
            info("disk4", "FNIRSI IAP", 1_048_576, "Disk Image", false),
            info("disk4", "FNIRSI IAP", 1_048_576, "USB", true),
            info("disk4", "FNIRSI IAP", 0, "USB", false),
            info("disk4;rm", "FNIRSI IAP", 1_048_576, "USB", false),
        ] {
            assert_eq!(iap_from_info(refused.as_bytes()).unwrap(), None, "{refused}");
        }
    }
}
