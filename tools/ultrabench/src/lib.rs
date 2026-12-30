//! ultrabench: see main.rs. Split into a library so that the fake dongle and the tests can use the same code.
pub mod car;
pub mod config;
pub mod link;
pub mod video;
#[path = "../../climate/vehicle_msg.rs"]
pub mod vehicle_msg;
