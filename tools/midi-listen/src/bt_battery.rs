//! Classic mode (branch `main`: left half = central, Bluetooth to this Mac):
//! read both halves' battery straight from the keyboard's GATT battery
//! services with CoreBluetooth.
//!
//! ZMK exposes two Battery services on the central (left half):
//! - Zephyr's own BAS: the LEFT half's level (no User Description).
//! - ZMK's proxy BAS (`central_bas_proxy.c`): one level per peripheral, each
//!   with a User Description descriptor "Peripheral 0" = the RIGHT half.
//!
//! The keyboard is already connected to macOS for HID, so it does not
//! advertise: `retrieveConnectedPeripheralsWithServices` finds it.

use std::cell::RefCell;
use std::collections::BTreeMap;

use objc2::rc::Retained;
use objc2::runtime::ProtocolObject;
use objc2::{AnyThread, DefinedClass, MainThreadMarker, MainThreadOnly, define_class, msg_send};
use objc2_core_bluetooth::{
  CBCentralManager, CBCentralManagerDelegate, CBCharacteristic, CBManagerState, CBPeripheral,
  CBPeripheralDelegate, CBService, CBUUID,
};
use objc2_foundation::{NSArray, NSDate, NSError, NSObject, NSObjectProtocol, NSRunLoop, NSString};

const BAS: &str = "180F";
const LEVEL: &str = "2A19";
const CUD: &str = "2901";

#[derive(Default, Clone)]
pub struct Level {
  pub device: String,
  pub level: Option<u8>,
  pub is_peripheral: bool,
}

#[derive(Default)]
pub struct Ivars {
  /// Keyed by characteristic address (stable while the run lasts).
  levels: RefCell<BTreeMap<usize, Level>>,
  peripherals: RefCell<Vec<Retained<CBPeripheral>>>,
  status: RefCell<String>,
}

fn uuid(s: &str) -> Retained<CBUUID> {
  unsafe { CBUUID::UUIDWithString(&NSString::from_str(s)) }
}

fn key(c: &CBCharacteristic) -> usize {
  c as *const CBCharacteristic as usize
}

define_class!(
  #[unsafe(super(NSObject))]
  #[thread_kind = MainThreadOnly]
  #[name = "ZmkBatteryBtDelegate"]
  #[ivars = Ivars]
  pub struct Delegate;

  unsafe impl NSObjectProtocol for Delegate {}

  unsafe impl CBCentralManagerDelegate for Delegate {
    #[unsafe(method(centralManagerDidUpdateState:))]
    fn did_update_state(&self, central: &CBCentralManager) {
      let state = unsafe { central.state() };
      if state != CBManagerState::PoweredOn {
        *self.ivars().status.borrow_mut() = format!(
          "Bluetooth not usable (state {}): is it on, and does this terminal have \
           Bluetooth permission (System Settings > Privacy & Security > Bluetooth)?",
          state.0
        );
        return;
      }
      let services = NSArray::from_retained_slice(&[uuid(BAS)]);
      let found = unsafe { central.retrieveConnectedPeripheralsWithServices(&services) };
      for p in found.iter() {
        unsafe {
          p.setDelegate(Some(ProtocolObject::from_ref(self)));
          central.connectPeripheral_options(&p, None);
        }
        self.ivars().peripherals.borrow_mut().push(p);
      }
      if self.ivars().peripherals.borrow().is_empty() {
        *self.ivars().status.borrow_mut() =
          "No Bluetooth keyboard with a battery service is connected to this Mac.".into();
      }
    }

    #[unsafe(method(centralManager:didConnectPeripheral:))]
    fn did_connect(&self, _central: &CBCentralManager, p: &CBPeripheral) {
      let services = NSArray::from_retained_slice(&[uuid(BAS)]);
      unsafe { p.discoverServices(Some(&services)) };
    }
  }

  unsafe impl CBPeripheralDelegate for Delegate {
    #[unsafe(method(peripheral:didDiscoverServices:))]
    fn did_discover_services(&self, p: &CBPeripheral, _error: Option<&NSError>) {
      let Some(services) = (unsafe { p.services() }) else {
        return;
      };
      let chars = NSArray::from_retained_slice(&[uuid(LEVEL)]);
      for s in services.iter() {
        unsafe { p.discoverCharacteristics_forService(Some(&chars), &s) };
      }
    }

    #[unsafe(method(peripheral:didDiscoverCharacteristicsForService:error:))]
    fn did_discover_chars(&self, p: &CBPeripheral, s: &CBService, _error: Option<&NSError>) {
      let Some(chars) = (unsafe { s.characteristics() }) else {
        return;
      };
      let device = unsafe { p.name() }
        .map(|n| n.to_string())
        .unwrap_or_else(|| "?".into());
      for c in chars.iter() {
        self.ivars().levels.borrow_mut().insert(
          key(&c),
          Level {
            device: device.clone(),
            ..Default::default()
          },
        );
        unsafe {
          p.readValueForCharacteristic(&c);
          p.discoverDescriptorsForCharacteristic(&c);
        }
      }
    }

    #[unsafe(method(peripheral:didUpdateValueForCharacteristic:error:))]
    fn did_update_value(&self, _p: &CBPeripheral, c: &CBCharacteristic, _error: Option<&NSError>) {
      let byte = unsafe { c.value() }.and_then(|d| d.to_vec().first().copied());
      if let Some(l) = self.ivars().levels.borrow_mut().get_mut(&key(c)) {
        l.level = byte;
      }
    }

    #[unsafe(method(peripheral:didDiscoverDescriptorsForCharacteristic:error:))]
    fn did_discover_descriptors(
      &self,
      _p: &CBPeripheral,
      c: &CBCharacteristic,
      _error: Option<&NSError>,
    ) {
      let cud = uuid(CUD);
      let has_cud = unsafe { c.descriptors() }
        .is_some_and(|ds| ds.iter().any(|d| unsafe { d.UUID() }.isEqual(Some(&cud))));
      if let Some(l) = self.ivars().levels.borrow_mut().get_mut(&key(c)) {
        l.is_peripheral = has_cud;
      }
    }
  }
);

impl Delegate {
  fn new(mtm: MainThreadMarker) -> Retained<Self> {
    let this = Self::alloc(mtm).set_ivars(Ivars::default());
    unsafe { msg_send![super(this), init] }
  }
}

/// Read every battery level of every connected Bluetooth keyboard whose name
/// contains `wanted`. Err = a message to print.
pub fn read(wanted: &str) -> Result<Vec<Level>, String> {
  let mtm = MainThreadMarker::new().ok_or("bt_battery::read: not on the main thread")?;
  let delegate = Delegate::new(mtm);
  let _manager = unsafe {
    CBCentralManager::initWithDelegate_queue(
      CBCentralManager::alloc(),
      Some(ProtocolObject::from_ref(&*delegate)),
      None,
    )
  };
  // Run the main loop until every level and descriptor arrived, max 6 s.
  let run_loop = NSRunLoop::mainRunLoop();
  for _ in 0..60 {
    let until = NSDate::dateWithTimeIntervalSinceNow(0.1);
    run_loop.runUntilDate(&until);
    let levels = delegate.ivars().levels.borrow();
    if !levels.is_empty() && levels.values().all(|l| l.level.is_some()) {
      // one more beat so the descriptor callbacks land too
      drop(levels);
      run_loop.runUntilDate(&NSDate::dateWithTimeIntervalSinceNow(0.5));
      break;
    }
    if !delegate.ivars().status.borrow().is_empty() {
      break;
    }
  }
  let status = delegate.ivars().status.borrow().clone();
  let levels: Vec<Level> = delegate
    .ivars()
    .levels
    .borrow()
    .values()
    .filter(|l| l.device.contains(wanted))
    .cloned()
    .collect();
  if levels.is_empty() {
    let mut seen: Vec<String> = delegate
      .ivars()
      .levels
      .borrow()
      .values()
      .map(|l| format!("{} {:?}", l.device, l.level))
      .collect();
    seen.dedup();
    return Err(if status.is_empty() {
      format!(
        "No connected Bluetooth keyboard named \"{wanted}\" answered with a battery level \
         (battery services seen: {}).",
        if seen.is_empty() {
          "none".to_string()
        } else {
          seen.join(", ")
        }
      )
    } else {
      status
    });
  }
  Ok(levels)
}
