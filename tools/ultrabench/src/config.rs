//! The configuration pushed to OCBM. The Ultra part follows the settings with which OCBM's Mac app got an iPhone to
//! report `ultraEnabled=YES` (OCBM docs/ops/04_OPEN_ITEMS.md, "lever set B").
use livi_vehicle::bplist::Value;

pub const HIGH: &str = livi_vehicle::vehicle_state::HIGH_PRIORITY_DATASTREAM_UUID;
pub const NORMAL: &str = livi_vehicle::vehicle_state::DATASTREAM_UUID;
pub const LIMIT: usize = 65514;

#[derive(Clone)]
pub struct Options { pub w: usize, pub h: usize, pub fps: u32, pub ultra: bool, pub night: bool }

const CLUSTER: (usize, usize) = (1280, 480);        // Ultra wants a second screen; its picture is thrown away
const DIAGONAL_MM: f64 = 203.0;                      // 8 inch

fn mm(w: usize, h: usize) -> (u32, u32) {
    let d = ((w * w + h * h) as f64).sqrt();
    ((DIAGONAL_MM * w as f64 / d) as u32, (DIAGONAL_MM * h as f64 / d) as u32)
}

pub fn yaml(o: &Options, car: &Value) -> Result<String, String> {
    let (w, h, fps) = (o.w, o.h, o.fps);
    let ((mw, mh), (cw, ch)) = (mm(w, h), CLUSTER);
    let area = |w, h| format!("    viewAreas:\n    - viewArea: {{originX: 0, originY: 0, width: {w}, height: {h}}}\n      safeArea: {{originX: 0, originY: 0, width: {w}, height: {h}}}\n      drawUIOutsideSafeArea: false\n");
    let (main_id, cluster_id) = if o.ultra { ("Center_Display", "Cluster_Display") } else { ("ub-main", "ub-cluster") };
    let mut y = format!("name: \"ultrabench\"\nwireless: true\nrightHandDrive: false\npairing: just_works\nandroid_auto: false\nwifi_ap: true\nmic_host_eld: false\n\
        displayPanelsConfig:\n  mainDisplayPanel:\n    displayPanelID: DisplayPanel.Main\n    pixelDimensions: {{width: {w}, height: {h}}}\n    physicalDimensions: {{width: {mw}, height: {mh}}}\n");
    if o.ultra {
        y += &format!("  altDisplayPanels:\n  - displayPanelID: DisplayPanel.Alt1\n    pixelDimensions: {{width: {cw}, height: {ch}}}\n    displayProperties: [showsInstruments]\n");
    } else { y += "  altDisplayPanels: []\n" }
    y += &format!("videoStreamsConfig:\n  mainVideoStream:\n    videoStreamID: VideoStream.Main\n    pixelDimensions: {{width: {w}, height: {h}}}\n    maxFPS: {fps}\n{}", area(w, h));
    y += "    hidConfig:\n      touchScreenMode: \"High Fidelty\"\n      touchScreenSupportsMultiTouch: false\n      mediaButtonsSupport: true\n    primaryInput: Touchscreen\n";
    if o.ultra {
        y += &format!("  altVideoStreams:\n  - videoStreamID: VideoStream.Alt1\n    pixelDimensions: {{width: {cw}, height: {ch}}}\n    maxFPS: 30\n{}    initialURL: \"maps:/car/instrumentcluster/map\"\n", area(cw, ch));
    } else { y += "  altVideoStreams: []\n" }
    // H.264, because that is what the car's unit can decode; the adapter answers SETUP by itself
    y += "accessoryConfig:\n  enablesHEVC: false\n  enablesViewAreas: true\n  appDrivenSetup: false\n";
    y += &format!("data_streams:\n  relay:\n    - {HIGH}\n    - {NORMAL}\nsetup_features:\n  if_proposed:\n    - {}\ninfo_extensions:\n  vehicleStateProtocolInfo: ", livi_vehicle::vehicle_state::FEATURE);
    flow(car, &mut y);
    // the dock with the climate row belongs to a display that is described here
    let panel = |id: &str, w, h, (mw, mh): (u32, u32), cluster: bool| {
        let plugin = if cluster { format!(", displayPlugins: [{{uid: {id}, videoStreams: [{id}]}}]") } else { String::new() };
        format!("    - {{uid: {id}, widthPixels: {w}, heightPixels: {h}, widthPhysical: {mw}, heightPhysical: {mh}, properties: [{}], initialVideoStreams: [{{uuid: {id}, originXPixels: 0, originYPixels: 0, zIndex: 0}}]{plugin}}}\n",
            if cluster { "showsInstruments" } else { "" })
    };
    y += "\n  displayPanels:\n";
    y += &panel(main_id, w, h, (mw, mh), false);
    if o.ultra { y += &panel(cluster_id, cw, ch, mm(cw, ch), true) }
    y += &format!("display_uuids:\n  main: {main_id}\n  alt: {cluster_id}\n");
    if o.ultra {
        y += "theme_asset:\n  identifier: \"44C9FA31EC\"\n  version: 985\n  sdk_version: \"19.0\"\n\
              carplay_start_session:\n  wired: false\n  wireless: true\n  mutual_auth: false\n  theme_assets: true\n";
    }
    if y.len() > LIMIT { return Err(format!("the configuration is {} bytes, OCBM takes {LIMIT}", y.len())) }
    Ok(y)
}

/// YAML on one line
fn flow(v: &Value, y: &mut String) {
    match v {
        Value::Bool(b) => *y += if *b { "true" } else { "false" },
        Value::Int(n) => *y += &n.to_string(),
        Value::Real(f) => *y += &format!("{f:?}"),
        Value::String(s) => *y += &serde_json::to_string(s).unwrap(),
        Value::Data(_) => *y += "\"\"",
        Value::Array(a) => { y.push('['); for (i, x) in a.iter().enumerate() { if i > 0 { y.push(',') } flow(x, y) } y.push(']') }
        Value::Dict(d) => { y.push('{'); for (i, (k, x)) in d.iter().enumerate() { if i > 0 { y.push(',') } *y += &serde_json::to_string(k).unwrap(); *y += ": "; flow(x, y) } y.push('}') }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn the_configuration_is_yaml_of_a_size_ocbm_takes() {
        for ultra in [false, true] {
            let car = crate::car::Car::new(ultra).description();
            let y = yaml(&Options { w: 800, h: 480, fps: 30, ultra, night: false }, &car).unwrap();
            let v: serde_yaml::Value = serde_yaml::from_str(&y).unwrap();
            println!("ultra {ultra}: {} bytes", y.len());
            let a = &v["info_extensions"]["vehicleStateProtocolInfo"]["pluginConfigs"][0]["accessories"];
            let got: Vec<i64> = a.as_sequence().unwrap().iter().map(|x| x["iid"].as_i64().unwrap()).collect();
            println!("{got:?}");
            assert!(got.contains(&512) && got.contains(&5632), "{got:?}");
            assert_eq!(v["theme_asset"].is_null(), !ultra);
            assert!(!v["accessoryConfig"]["enablesHEVC"].as_bool().unwrap());
        }
    }
}
