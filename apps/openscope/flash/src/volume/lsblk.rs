// Linux: the FNIRSI IAP volume from `lsblk -J -b -o NAME,LABEL,SIZE,RM,TYPE,MOUNTPOINT`;
// the device is /dev/sdX (or /dev/sdXN when the stick has a partition table),
// unmounted with udisksctl before it is written.
use super::{is_iap, IapVolume};
use serde_json::Value;

/// The lsblk invocation `find` runs.
pub const LSBLK_ARGS: [&str; 4] = ["-J", "-b", "-o", "NAME,LABEL,SIZE,RM,TYPE,MOUNTPOINT"];

/// lsblk versions differ: numbers may come as strings, booleans as "1"/"0",
/// and older ones escape spaces in labels as `\x20`.
fn number(v: &Value) -> Option<u64> {
    v.as_u64().or_else(|| v.as_str().and_then(|s| s.trim().parse().ok()))
}

fn text(v: &Value) -> String {
    v.as_str().unwrap_or("").replace("\\x20", " ").trim().to_string()
}

fn collect(devs: &[Value], out: &mut Vec<IapVolume>) {
    for d in devs {
        let name = text(&d["name"]);
        let label = text(&d["label"]);
        let size = number(&d["size"]).unwrap_or(0);
        let kind = text(&d["type"]);
        let valid_name = !name.is_empty() && name.chars().all(|c| c.is_ascii_alphanumeric() || c == '/');
        if valid_name && (kind == "disk" || kind == "part") && is_iap(&label, size) {
            let mount = text(&d["mountpoint"]);
            out.push(IapVolume {
                device: if name.starts_with("/dev/") { name.clone() } else { format!("/dev/{name}") },
                id: name.trim_start_matches("/dev/").to_string(),
                size,
                label,
                mount_point: (!mount.is_empty()).then_some(mount),
            });
        }
        if let Some(children) = d["children"].as_array() {
            collect(children, out);
        }
    }
}

/// Every IAP volume in lsblk's JSON output.
pub fn parse(json: &str) -> Result<Vec<IapVolume>, String> {
    // Some versions print a raw `\x20` inside strings, which is not valid JSON.
    let v: Value = serde_json::from_str(json)
        .or_else(|_| serde_json::from_str(&json.replace("\\x20", " ")))
        .map_err(|e| format!("lsblk output is not JSON: {e}"))?;
    let devs = v["blockdevices"].as_array().ok_or("lsblk output has no blockdevices")?;
    let mut out = Vec::new();
    collect(devs, &mut out);
    Ok(out)
}

/// Every attached FNIRSI IAP volume.
#[cfg(target_os = "linux")]
pub fn find() -> Result<Vec<IapVolume>, String> {
    let out =
        std::process::Command::new("lsblk").args(LSBLK_ARGS).output().map_err(|e| format!("cannot run lsblk: {e}"))?;
    if !out.status.success() {
        return Err(format!("lsblk failed: {}", String::from_utf8_lossy(&out.stderr).trim()));
    }
    parse(&String::from_utf8_lossy(&out.stdout))
}

/// Unmounts the volume if it is mounted: `udisksctl unmount -b`, else `umount`.
#[cfg(target_os = "linux")]
pub fn unmount(v: &IapVolume) -> Result<(), String> {
    use std::process::Command;
    if v.mount_point.is_none() {
        return Ok(());
    }
    let udisks = Command::new("udisksctl").args(["unmount", "--no-user-interaction", "-b", &v.device]).output();
    if udisks.is_ok_and(|o| o.status.success()) {
        return Ok(());
    }
    match Command::new("umount").arg(&v.device).output() {
        Ok(o) if o.status.success() => Ok(()),
        Ok(o) => Err(format!("cannot unmount {}: {}", v.device, String::from_utf8_lossy(&o.stderr).trim())),
        Err(e) => Err(format!("cannot unmount {}: {e}", v.device)),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    // lsblk 2.39 (util-linux): numbers and booleans are JSON types.
    const NEW: &str = r#"{
   "blockdevices": [
      {"name":"nvme0n1", "label":null, "size":512110190592, "rm":false, "type":"disk", "mountpoint":null,
         "children": [
            {"name":"nvme0n1p1", "label":"ESP", "size":536870912, "rm":false, "type":"part", "mountpoint":"/boot/efi"},
            {"name":"nvme0n1p2", "label":"FNIRSI IAP", "size":511571132416, "rm":false, "type":"part", "mountpoint":"/"}
         ]
      },
      {"name":"sdb", "label":"FNIRSI IAP", "size":1048576, "rm":true, "type":"disk", "mountpoint":"/media/me/FNIRSI IAP"},
      {"name":"loop0", "label":"FNIRSI IAP", "size":1048576, "rm":false, "type":"loop", "mountpoint":null}
   ]
}"#;

    // lsblk 2.34: everything is a string, spaces escaped.
    const OLD: &str = r#"{
   "blockdevices": [
      {"name": "sdc", "label": null, "size": "1049088", "rm": "1", "type": "disk", "mountpoint": null,
         "children": [
            {"name": "sdc1", "label": "FNIRSI\x20IAP", "size": "1048576", "rm": "1", "type": "part", "mountpoint": null}
         ]
      },
      {"name": "sdd", "label": "NO NAME", "size": "8388608", "rm": "1", "type": "disk", "mountpoint": null}
   ]
}"#;

    #[test]
    fn finds_whole_disk_volume() {
        let v = parse(NEW).unwrap();
        assert_eq!(v.len(), 1, "{v:?}");
        assert_eq!(v[0].device, "/dev/sdb");
        assert_eq!(v[0].id, "sdb");
        assert_eq!(v[0].size, 1_048_576);
        assert_eq!(v[0].mount_point.as_deref(), Some("/media/me/FNIRSI IAP"));
    }

    #[test]
    fn finds_partition_in_old_format() {
        let v = parse(OLD).unwrap();
        assert_eq!(v.len(), 1, "{v:?}");
        assert_eq!(v[0].device, "/dev/sdc1");
        assert_eq!(v[0].label, "FNIRSI IAP");
        assert_eq!(v[0].mount_point, None);
        // The same, escaped as valid JSON.
        assert_eq!(parse(&OLD.replace("\\x20", "\\\\x20")).unwrap(), v);
    }

    #[test]
    fn rejects_garbage() {
        assert!(parse("lsblk: unknown column").is_err());
        assert!(parse("{}").is_err());
        assert!(parse(r#"{"blockdevices":[]}"#).unwrap().is_empty());
    }
}
