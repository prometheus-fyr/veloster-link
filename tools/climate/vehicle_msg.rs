//! The climate message from the unit (app/cplink/cpdatc.h), turned into the signal names LIVI's `set_climate` and
//! `set_gauges` take. Meant for the bridge on the dongle; tried out by livi_check.sh.
use serde_json::{Map, Value, json};

pub type Signals = Map<String, Value>;
const LEN: usize = 20;
const FAN_STEPS: f64 = 8.0;

/// (climate, gauges), or None for a message of another version or length. Only what the car knows is in there.
pub fn signals(m: &[u8]) -> Option<(Signals, Signals)> {
    if m.len() < LEN || m[0] != 1 {
        return None;
    }
    let valid = u16::from_le_bytes([m[2], m[3]]);
    let tenth = |at: usize| f64::from(i16::from_le_bytes([m[at], m[at + 1]])) / 10.0;
    let (mut climate, mut gauges) = (Map::new(), Map::new());
    let mut put = |bit: u16, name: &str, v: Value| {
        if valid & bit != 0 {
            climate.insert(format!("Vehicle.Cabin.HVAC.{name}"), v);
        }
    };
    put(1, "IsOn", json!(m[4] != 0));
    put(2, "IsAuto", json!(m[5] != 0));
    put(4, "IsAirConditioningActive", json!(m[6] != 0));
    put(8, "IsZoneSyncActive", json!(m[7] == 0));
    put(16, "IsMaxDefrostActive", json!(m[8] != 0));
    put(32, "IsMiddleVentOpen", json!(m[9] & 1 != 0));
    put(32, "IsLowerVentOpen", json!(m[9] & 2 != 0));
    put(32, "IsUpperVentOpen", json!(m[9] & 4 != 0));
    put(64, "Station.Row1.Driver.FanSpeed", json!((f64::from(m[10]) * 100.0 / FAN_STEPS).round()));
    put(128, "Station.Row1.Driver.Temperature", json!(tenth(12)));
    put(256, "Station.Row1.Passenger.Temperature", json!(tenth(14)));
    if valid & 512 != 0 {
        gauges.insert("Vehicle.Exterior.AirTemperature".into(), json!(tenth(16)));
    }
    Some((climate, gauges))
}
