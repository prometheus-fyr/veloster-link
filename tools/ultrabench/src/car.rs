//! The car on the bench: a climate state changed by keys, told to the iPhone through LIVI's vehicle state.
use crate::vehicle_msg;
use livi_vehicle::opack::{self, Value};
use livi_vehicle::vehicle_state::{Lane, VehicleState};

/// What this car has, by LIVI's accessory numbers: navigation, climate, automaker settings and seats, audio, media, now
/// playing, resources, environmental conditions, units. LIVI describes many more things; leaving them out keeps the
/// description small enough for OCBM (65514 bytes for the whole configuration).
const KEPT: &[i64] = &[256, 512, 1024, 1280, 2304, NOW_PLAYING, 4096, RESOURCES, 5632, 5888];
const NOW_PLAYING: i64 = 4352;
const RESOURCES: i64 = 768;

pub struct Car { state: VehicleState, pub sim: Sim }

#[derive(Clone, PartialEq, Debug)]
pub struct Sim { pub on: bool, pub auto: bool, pub ac: bool, pub driver: i16, pub passenger: i16, pub fan: u8, pub mode: usize, pub outside: i16 }
impl Default for Sim {
    fn default() -> Self { Self { on: true, auto: true, ac: true, driver: 225, passenger: 225, fan: 3, mode: 0, outside: 45 } }
}
const MODES: [(u8, &str); 5] = [(1, "face"), (3, "face+floor"), (2, "floor"), (6, "floor+windshield"), (4, "windshield")];

impl Sim {
    /// the same 20 bytes the unit will send (app/cplink/cpdatc.h)
    pub fn message(&self) -> [u8; 20] {
        let mut m = [0; 20];
        m[0] = 1;
        m[2..4].copy_from_slice(&0x3ffu16.to_le_bytes());
        let on = u8::from(self.on);
        m[4..12].copy_from_slice(&[on, on & u8::from(self.auto), on & u8::from(self.ac), u8::from(self.driver != self.passenger),
            u8::from(self.mode == 4), MODES[self.mode].0, on * self.fan, 0]);
        for (at, v) in [(12, self.driver), (14, self.passenger), (16, self.outside)] { m[at..at + 2].copy_from_slice(&v.to_le_bytes()) }
        m
    }
    pub fn warmer(&mut self, by: i16) { self.driver = (self.driver + by).clamp(170, 320); self.passenger = self.driver }
    pub fn blow(&mut self, by: i8) { self.fan = self.fan.saturating_add_signed(by).min(8); self.auto = false }
    pub fn next_mode(&mut self) { self.mode = (self.mode + 1) % MODES.len() }
    pub fn text(&self) -> String {
        if !self.on { return "climate off".into() }
        format!("{}.{} C  fan {}  {}{}{}", self.driver / 10, self.driver % 10, self.fan, MODES[self.mode].1,
            if self.ac { "  A/C" } else { "" }, if self.auto { "  AUTO" } else { "" })
    }
}

impl Car {
    pub fn new(ultra: bool) -> Self {
        let mut state = VehicleState::new(false, "ultrabench", "").with_climate(true);
        if ultra { state = state.with_variant("DBX") }
        let mut car = Self { state, sim: Sim::default() };
        car.changed();
        car
    }

    /// for `/info`: the description of the car
    pub fn description(&self) -> livi_vehicle::bplist::Value {
        use livi_vehicle::bplist::Value as P;
        fn cut(v: P) -> P {
            match v {
                P::Dict(d) => P::Dict(d.into_iter().map(|(k, v)| match (k.as_str(), v) {
                    ("accessories", P::Array(a)) => (k, P::Array(a.into_iter().filter(|x| x.get("iid").and_then(P::as_int).is_some_and(|i| KEPT.contains(&(i as i64)))).collect())),
                    (_, v) => (k, cut(v)),
                }).collect()),
                P::Array(a) => P::Array(a.into_iter().map(|x| cut(x)).collect()),
                v => v,
            }
        }
        cut(self.state.info_entry().1)
    }

    /// The simulated climate has changed: what the phone has to hear
    pub fn changed(&mut self) -> Vec<Vec<u8>> {
        let (climate, gauges) = vehicle_msg::signals(&self.sim.message()).expect("our own message");
        let mut out = self.state.set_climate(&climate);
        out.extend(self.state.set_gauges(&gauges));
        out.into_iter().map(|(_, m)| m).collect()
    }

    /// A message from the phone: the answers, and a line for the log
    pub fn heard(&mut self, high: bool, m: &[u8]) -> (Vec<Vec<u8>>, String) {
        let before = self.state.climate();
        let answers = self.state.handle(if high { Lane::High } else { Lane::Normal }, m);
        let what = opened(m).and_then(|r| r.get("command").and_then(Value::as_str).map(String::from)).unwrap_or("unreadable".into());
        let mut log = format!("phone: {what}");
        let after = self.state.climate();
        if let (Some(a), Some(b)) = (&after, &before) {
            for (k, v) in a.iter().filter(|(k, v)| b.get(*k) != Some(*v)) {
                log += &format!("  [phone sets {} = {v}]", k.trim_start_matches("Vehicle.Cabin.HVAC."));
            }
        }
        // the real car is not controlled from the phone (docs/CLIMATE-BRIDGE.md): say what the car has instead
        let mut out: Vec<_> = answers.into_iter().map(|(_, m)| self.same_as_described(m)).collect();
        if before != after { out.extend(self.changed()) }
        (out, log)
    }

    /// `configResponse` repeats the description; it must list the same things as `/info`
    fn same_as_described(&self, m: Vec<u8>) -> Vec<u8> {
        let Some(Value::Dict(mut d)) = opened(&m) else { return m };
        if !d.iter().any(|(k, v)| k.as_str() == Some("command") && v.as_str() == Some("configResponse")) { return m }
        for (k, v) in &mut d {
            if k.as_str() != Some("values") { continue }
            if let Value::Dict(vals) = v {
                for (_, list) in vals.iter_mut().filter(|(k, _)| k.as_str() == Some("accessories")) {
                    if let Value::Array(a) = list { a.retain(|x| x.get("iid").and_then(Value::as_int).is_some_and(|i| KEPT.contains(&i))) }
                }
            }
        }
        packed(&Value::Dict(d))
    }
}

pub fn opened(m: &[u8]) -> Option<Value> { opack::decode(opack::decode(m)?.get("pluginData")?.as_data()?) }
pub fn packed(v: &Value) -> Vec<u8> {
    opack::encode(&opack::dict([("pluginID", Value::Int(0)), ("pluginData", Value::Data(opack::encode(v)))]))
}
