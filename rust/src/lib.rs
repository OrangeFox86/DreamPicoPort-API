use libloading::Library;
use std::ffi::{c_char, c_void, CStr, CString};
use std::fmt;
#[cfg(windows)]
use std::path::Path;
use std::ptr;
use std::sync::mpsc::{self, Receiver, RecvTimeoutError, Sender};
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::Duration;

pub type Result<T> = std::result::Result<T, DppError>;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(i32)]
pub enum Status {
    Ok = 0,
    InvalidArgument = 1,
    DeviceError = 2,
    OutOfMemory = 3,
    Exception = 4,
}

impl Status {
    fn from_raw(value: i32) -> Option<Self> {
        match value {
            0 => Some(Self::Ok),
            1 => Some(Self::InvalidArgument),
            2 => Some(Self::DeviceError),
            3 => Some(Self::OutOfMemory),
            4 => Some(Self::Exception),
            _ => None,
        }
    }
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(i16)]
pub enum Command {
    Success = 0x0a,
    Attention = 0x0b,
    Failure = 0x0f,
    Invalid = 0xfe,
    SendFailure = -1,
    Timeout = -2,
    Disconnect = -3,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u8)]
pub enum Hat {
    Centered = 0,
    Up = 1,
    UpRight = 2,
    Right = 3,
    DownRight = 4,
    Down = 5,
    DownLeft = 6,
    Left = 7,
    UpLeft = 8,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u8)]
pub enum GamepadState {
    Unavailable = 0,
    NotConnected = 1,
    Connected = 2,
}

impl TryFrom<u8> for GamepadState {
    type Error = DppError;

    fn try_from(value: u8) -> Result<Self> {
        match value {
            0 => Ok(Self::Unavailable),
            1 => Ok(Self::NotConnected),
            2 => Ok(Self::Connected),
            _ => Err(DppError::new(
                None,
                format!("Unknown gamepad state: {value}"),
            )),
        }
    }
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u8)]
pub enum Button {
    A = 0,
    B = 1,
    C = 2,
    X = 3,
    Y = 4,
    Z = 5,
    DpadRight = 6,
    DpadLeft = 7,
    DpadDown = 8,
    DpadUp = 9,
    D = 10,
    Start = 11,
    Vmu1A = 12,
    Vmu1B = 15,
    Vmu1Up = 16,
    Vmu1Down = 17,
    Vmu1Left = 18,
    Vmu1Right = 19,
    ChangeDetect = 20,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct DppError {
    pub status: Option<Status>,
    pub message: String,
}

impl DppError {
    fn new(status: Option<Status>, message: impl Into<String>) -> Self {
        Self {
            status,
            message: message.into(),
        }
    }
}

impl fmt::Display for DppError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(formatter, "{}", self.message)
    }
}

impl std::error::Error for DppError {}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Filter {
    pub serial: Option<String>,
    pub index: u32,
    pub vendor_id: u16,
    pub product_id: u16,
    pub min_bcd_device: u16,
    pub max_bcd_device: u16,
}

impl Default for Filter {
    fn default() -> Self {
        Self {
            serial: None,
            index: 0,
            vendor_id: 0x1209,
            product_id: 0x2f07,
            min_bcd_device: 0x0121,
            max_bcd_device: 0xffff,
        }
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Response<T> {
    pub command: i16,
    pub data: Option<T>,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct MapleData {
    pub packet: Vec<u8>,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Maple32Data {
    pub packet: Vec<u32>,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct RawData {
    pub payload: Vec<u8>,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct PlayerResetData {
    pub num_reset: u8,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct SummaryFunction {
    pub code: u32,
    pub definition: u32,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct SummaryPeripheral {
    pub functions: Vec<SummaryFunction>,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct SummaryData {
    pub peripherals: Vec<SummaryPeripheral>,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct InterfaceVersionData {
    pub major: u8,
    pub minor: u8,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct ControllerState {
    pub x: i8,
    pub y: i8,
    pub z: i8,
    pub rz: i8,
    pub rx: i8,
    pub ry: i8,
    pub hat: u8,
    pub buttons: u32,
    pub pad: u8,
}

impl ControllerState {
    pub fn is_pressed(&self, button: Button) -> bool {
        self.buttons & (1 << button as u8) != 0
    }
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct GamepadsData {
    pub states: [GamepadState; 4],
}

pub struct PendingCommand<T> {
    pub id: u64,
    response: Receiver<Result<Response<T>>>,
}

impl<T> PendingCommand<T> {
    pub fn wait(self) -> Result<Response<T>> {
        self.response
            .recv()
            .map_err(|_| DppError::new(None, "Native response channel closed"))?
    }

    pub fn wait_timeout(self, timeout: Duration) -> Result<Response<T>> {
        match self.response.recv_timeout(timeout) {
            Ok(response) => response,
            Err(RecvTimeoutError::Timeout) => Err(DppError::new(
                None,
                "Timed out waiting for wrapper response",
            )),
            Err(RecvTimeoutError::Disconnected) => {
                Err(DppError::new(None, "Native response channel closed"))
            }
        }
    }
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CFilter {
    serial: *const c_char,
    index: u32,
    vendor_id: u16,
    product_id: u16,
    min_bcd_device: u16,
    max_bcd_device: u16,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CDeviceResult {
    status: i32,
    device: *mut c_void,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CCountResult {
    status: i32,
    count: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CVersionResult {
    status: i32,
    version: [u8; 3],
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CIntResult {
    status: i32,
    value: i32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CSizeResult {
    status: i32,
    value: usize,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CU8Result {
    status: i32,
    value: u8,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CControllerState {
    x: i8,
    y: i8,
    z: i8,
    rz: i8,
    rx: i8,
    ry: i8,
    hat: u8,
    buttons: u32,
    pad: u8,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CMapleResponse {
    status: i32,
    command: i16,
    packet: *const u8,
    count: usize,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CMaple32Response {
    status: i32,
    command: i16,
    packet: *const u32,
    count: usize,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CRawResponse {
    status: i32,
    command: i16,
    payload: *const u8,
    size: usize,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CResetResponse {
    status: i32,
    command: i16,
    num_reset: u8,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CEmptyResponse {
    status: i32,
    command: i16,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CSummaryFunction {
    code: u32,
    definition: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CSummaryPeripheral {
    functions: *const CSummaryFunction,
    count: usize,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CSummaryResponse {
    status: i32,
    command: i16,
    peripherals: *const CSummaryPeripheral,
    count: usize,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CInterfaceResponse {
    status: i32,
    command: i16,
    major: u8,
    minor: u8,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CControllerResponse {
    status: i32,
    command: i16,
    state: CControllerState,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct CGamepadsResponse {
    status: i32,
    command: i16,
    states: [u8; 4],
}

type RawAsyncCallback = unsafe extern "C" fn(i16, *const u8, usize, *mut c_void);
type DisconnectCallback = unsafe extern "C" fn(*const c_char, *mut c_void);
type Converter<T> = unsafe fn(*const c_void) -> Result<Response<T>>;

struct NativeApi {
    library: Library,
    last_error: unsafe extern "C" fn() -> *const c_char,
    _dependency: Option<Library>,
}

impl NativeApi {
    fn load() -> Result<Arc<Self>> {
        let explicit_path = std::env::var_os("DPP_TEST_LIBRARY")
            .or_else(|| std::env::var_os("DPP_NATIVE_LIBRARY"))
            .or_else(|| std::env::var_os("DPP_LIBRARY"));
        let path =
            explicit_path.unwrap_or_else(|| libloading::library_filename("dream_pico_port_api"));
        let dependency = Self::load_windows_dependency(&path)?;
        let library = unsafe { Library::new(&path) }.map_err(|error| {
            DppError::new(
                None,
                format!("Could not load native library {:?}: {error}", path),
            )
        })?;
        let last_error = unsafe {
            *library
                .get::<unsafe extern "C" fn() -> *const c_char>(b"dpp_last_error\0")
                .map_err(|error| DppError::new(None, format!("Missing dpp_last_error: {error}")))?
        };
        Ok(Arc::new(Self {
            library,
            last_error,
            _dependency: dependency,
        }))
    }

    #[cfg(windows)]
    fn load_windows_dependency(path: &std::ffi::OsStr) -> Result<Option<Library>> {
        let path = Path::new(path);
        if !path.is_absolute() {
            return Ok(None);
        }
        let Some(directory) = path.parent() else {
            return Ok(None);
        };
        let dependency = directory.join("libusb-1.0.dll");
        if !dependency.is_file() {
            return Ok(None);
        }
        unsafe { Library::new(&dependency) }
            .map(Some)
            .map_err(|error| {
                DppError::new(None, format!("Could not load {:?}: {error}", dependency))
            })
    }

    #[cfg(not(windows))]
    fn load_windows_dependency(_: &std::ffi::OsStr) -> Result<Option<Library>> {
        Ok(None)
    }

    unsafe fn symbol<T: Copy>(&self, name: &'static [u8]) -> Result<T> {
        self.library
            .get::<T>(name)
            .map(|symbol| *symbol)
            .map_err(|error| {
                DppError::new(
                    None,
                    format!("Could not load native symbol {:?}: {error}", name),
                )
            })
    }

    fn check_status(&self, status: i32) -> Result<()> {
        if status == Status::Ok as i32 {
            return Ok(());
        }
        let message = unsafe {
            let text = (self.last_error)();
            if text.is_null() {
                String::new()
            } else {
                CStr::from_ptr(text).to_string_lossy().into_owned()
            }
        };
        Err(DppError::new(
            Status::from_raw(status),
            if message.is_empty() {
                format!("DreamPicoPort operation failed with status {status}")
            } else {
                message
            },
        ))
    }

    fn native_filter(&self, filter: Option<&Filter>) -> Result<(CFilter, Option<CString>)> {
        let mut raw = CFilter {
            serial: ptr::null(),
            index: 0,
            vendor_id: 0,
            product_id: 0,
            min_bcd_device: 0,
            max_bcd_device: 0,
        };
        if let Some(filter) = filter {
            let init =
                unsafe { self.symbol::<unsafe extern "C" fn(*mut CFilter)>(b"dpp_filter_init\0")? };
            unsafe { init(&mut raw) };
            let serial = filter
                .serial
                .as_deref()
                .map(CString::new)
                .transpose()
                .map_err(|_| {
                    DppError::new(Some(Status::InvalidArgument), "Serial must not contain NUL")
                })?;
            raw.serial = serial.as_ref().map_or(ptr::null(), |value| value.as_ptr());
            raw.index = filter.index;
            raw.vendor_id = filter.vendor_id;
            raw.product_id = filter.product_id;
            raw.min_bcd_device = filter.min_bcd_device;
            raw.max_bcd_device = filter.max_bcd_device;
            Ok((raw, serial))
        } else {
            Ok((raw, None))
        }
    }
}

struct DisconnectContext {
    callback: Box<dyn Fn(String) + Send + Sync>,
}

struct DeviceInner {
    handle: *mut c_void,
    api: Arc<NativeApi>,
    gate: Mutex<()>,
    disconnect_callback: Mutex<Option<Box<DisconnectContext>>>,
}

// The handle is opaque; calls are serialized by `gate` and native callbacks
// retain an Arc<DeviceInner> until their user data is released.
unsafe impl Send for DeviceInner {}
unsafe impl Sync for DeviceInner {}

impl Drop for DeviceInner {
    fn drop(&mut self) {
        if !self.handle.is_null() {
            if let Ok(destroy) = unsafe {
                self.api
                    .symbol::<unsafe extern "C" fn(*mut c_void)>(b"dpp_destroy\0")
            } {
                unsafe { destroy(self.handle) };
            }
        }
    }
}

#[derive(Clone)]
pub struct DppDevice {
    inner: Arc<DeviceInner>,
}

impl DppDevice {
    fn from_handle(api: Arc<NativeApi>, handle: *mut c_void) -> Result<Self> {
        if handle.is_null() {
            return Err(DppError::new(
                Some(Status::DeviceError),
                "Native API returned a null device",
            ));
        }
        Ok(Self {
            inner: Arc::new(DeviceInner {
                handle,
                api,
                gate: Mutex::new(()),
                disconnect_callback: Mutex::new(None),
            }),
        })
    }

    fn lock(&self) -> Result<MutexGuard<'_, ()>> {
        self.inner
            .gate
            .lock()
            .map_err(|_| DppError::new(None, "Device lock poisoned"))
    }

    pub fn find(filter: Option<&Filter>) -> Result<Self> {
        let api = NativeApi::load()?;
        let (mut raw_filter, _serial) = api.native_filter(filter)?;
        let find = unsafe {
            api.symbol::<unsafe extern "C" fn(*const CFilter) -> CDeviceResult>(b"dpp_find\0")?
        };
        let result = unsafe {
            find(if filter.is_some() {
                &mut raw_filter
            } else {
                ptr::null()
            })
        };
        api.check_status(result.status)?;
        Self::from_handle(api, result.device)
    }

    pub fn open(file_descriptor: isize) -> Result<Self> {
        let api = NativeApi::load()?;
        let open =
            unsafe { api.symbol::<unsafe extern "C" fn(isize) -> CDeviceResult>(b"dpp_open\0")? };
        let result = unsafe { open(file_descriptor) };
        api.check_status(result.status)?;
        Self::from_handle(api, result.device)
    }

    pub fn count(filter: Option<&Filter>) -> Result<u32> {
        let api = NativeApi::load()?;
        let (mut raw_filter, _serial) = api.native_filter(filter)?;
        let count = unsafe {
            api.symbol::<unsafe extern "C" fn(*const CFilter) -> CCountResult>(b"dpp_get_count\0")?
        };
        let result = unsafe {
            count(if filter.is_some() {
                &mut raw_filter
            } else {
                ptr::null()
            })
        };
        api.check_status(result.status)?;
        Ok(result.count)
    }

    pub fn set_max_address(value: u64) -> Result<()> {
        let api = NativeApi::load()?;
        let set_max = unsafe { api.symbol::<unsafe extern "C" fn(u64)>(b"dpp_set_max_addr\0")? };
        unsafe { set_max(value) };
        Ok(())
    }

    pub fn serial(&self) -> Result<String> {
        self.read_string(b"dpp_get_serial\0")
    }

    pub fn last_device_error(&self) -> Result<String> {
        self.read_string(b"dpp_get_device_error\0")
    }

    fn read_string(&self, name: &'static [u8]) -> Result<String> {
        let _guard = self.lock()?;
        let getter = unsafe {
            self.inner.api.symbol::<unsafe extern "C" fn(
                *mut c_void,
                *mut c_char,
                usize,
                *mut usize,
            ) -> i32>(name)?
        };
        let mut required = 0;
        self.inner.api.check_status(unsafe {
            getter(self.inner.handle, ptr::null_mut(), 0, &mut required)
        })?;
        let mut buffer = vec![0u8; required];
        self.inner.api.check_status(unsafe {
            getter(
                self.inner.handle,
                buffer.as_mut_ptr().cast(),
                buffer.len(),
                &mut required,
            )
        })?;
        let c_string = CStr::from_bytes_until_nul(&buffer)
            .map_err(|_| DppError::new(None, "Native API returned an invalid string"))?;
        Ok(c_string.to_string_lossy().into_owned())
    }

    pub fn version(&self) -> Result<[u8; 3]> {
        let _guard = self.lock()?;
        let get = unsafe {
            self.inner
                .api
                .symbol::<unsafe extern "C" fn(*mut c_void) -> CVersionResult>(
                    b"dpp_get_version\0",
                )?
        };
        let result = unsafe { get(self.inner.handle) };
        self.inner.api.check_status(result.status)?;
        Ok(result.version)
    }

    pub fn is_connected(&self) -> Result<bool> {
        let _guard = self.lock()?;
        let get = unsafe {
            self.inner
                .api
                .symbol::<unsafe extern "C" fn(*mut c_void) -> CIntResult>(b"dpp_is_connected\0")?
        };
        let result = unsafe { get(self.inner.handle) };
        self.inner.api.check_status(result.status)?;
        Ok(result.value != 0)
    }

    pub fn num_waiting(&self) -> Result<usize> {
        let _guard = self.lock()?;
        let get = unsafe {
            self.inner
                .api
                .symbol::<unsafe extern "C" fn(*mut c_void) -> CSizeResult>(
                    b"dpp_get_num_waiting\0",
                )?
        };
        let result = unsafe { get(self.inner.handle) };
        self.inner.api.check_status(result.status)?;
        Ok(result.value)
    }

    pub fn interface_number(&self) -> Result<i32> {
        let _guard = self.lock()?;
        let get = unsafe {
            self.inner
                .api
                .symbol::<unsafe extern "C" fn(*mut c_void) -> CIntResult>(
                    b"dpp_get_interface_number\0",
                )?
        };
        let result = unsafe { get(self.inner.handle) };
        self.inner.api.check_status(result.status)?;
        Ok(result.value)
    }

    pub fn ep_in(&self) -> Result<u8> {
        self.read_u8(b"dpp_get_ep_in\0")
    }

    pub fn ep_out(&self) -> Result<u8> {
        self.read_u8(b"dpp_get_ep_out\0")
    }

    fn read_u8(&self, name: &'static [u8]) -> Result<u8> {
        let _guard = self.lock()?;
        let get = unsafe {
            self.inner
                .api
                .symbol::<unsafe extern "C" fn(*mut c_void) -> CU8Result>(name)?
        };
        let result = unsafe { get(self.inner.handle) };
        self.inner.api.check_status(result.status)?;
        Ok(result.value)
    }

    pub fn connect(&self) -> Result<()> {
        let _guard = self.lock()?;
        let callback = self
            .inner
            .disconnect_callback
            .lock()
            .map_err(|_| DppError::new(None, "Disconnect callback lock poisoned"))?;
        if callback.is_some() {
            return Err(DppError::new(
                Some(Status::InvalidArgument),
                "A disconnect callback is already installed",
            ));
        }
        let connect = unsafe {
            self.inner.api.symbol::<unsafe extern "C" fn(
                *mut c_void,
                Option<DisconnectCallback>,
                *mut c_void,
            ) -> i32>(b"dpp_connect\0")?
        };
        self.inner
            .api
            .check_status(unsafe { connect(self.inner.handle, None, ptr::null_mut()) })
    }

    pub fn connect_with_callback<F>(&self, callback: F) -> Result<()>
    where
        F: Fn(String) + Send + Sync + 'static,
    {
        let _guard = self.lock()?;
        let connect = unsafe {
            self.inner.api.symbol::<unsafe extern "C" fn(
                *mut c_void,
                Option<DisconnectCallback>,
                *mut c_void,
            ) -> i32>(b"dpp_connect\0")?
        };
        let mut slot = self
            .inner
            .disconnect_callback
            .lock()
            .map_err(|_| DppError::new(None, "Disconnect callback lock poisoned"))?;
        if slot.is_some() {
            return Err(DppError::new(
                Some(Status::InvalidArgument),
                "A disconnect callback is already installed",
            ));
        }
        *slot = Some(Box::new(DisconnectContext {
            callback: Box::new(callback),
        }));
        let user_data = slot.as_ref().unwrap().as_ref() as *const DisconnectContext as *mut c_void;
        let status = unsafe { connect(self.inner.handle, Some(disconnect_callback), user_data) };
        if status != Status::Ok as i32 {
            slot.take();
            return self.inner.api.check_status(status);
        }
        Ok(())
    }

    pub fn disconnect(&self) -> Result<()> {
        let _guard = self.lock()?;
        let disconnect = unsafe {
            self.inner
                .api
                .symbol::<unsafe extern "C" fn(*mut c_void) -> i32>(b"dpp_disconnect\0")?
        };
        self.inner
            .api
            .check_status(unsafe { disconnect(self.inner.handle) })?;
        self.inner
            .disconnect_callback
            .lock()
            .map_err(|_| DppError::new(None, "Disconnect callback lock poisoned"))?
            .take();
        Ok(())
    }

    pub fn send_maple(
        &self,
        packet: &[u8],
        emu: bool,
        timeout_ms: u32,
    ) -> Result<Response<MapleData>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendMapleSync>(b"dpp_send_maple_sync\0")?
        };
        let response = unsafe {
            send(
                self.inner.handle,
                packet.as_ptr(),
                packet.len(),
                i32::from(emu),
                timeout_ms,
            )
        };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_maple((&response as *const CMapleResponse).cast()) }
    }

    pub fn send_maple32(
        &self,
        packet: &[u32],
        emu: bool,
        timeout_ms: u32,
    ) -> Result<Response<Maple32Data>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendMaple32Sync>(b"dpp_send_maple32_sync\0")?
        };
        let response = unsafe {
            send(
                self.inner.handle,
                packet.as_ptr(),
                packet.len(),
                i32::from(emu),
                timeout_ms,
            )
        };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_maple32((&response as *const CMaple32Response).cast()) }
    }

    pub fn send_player_reset(
        &self,
        index: i8,
        timeout_ms: u32,
    ) -> Result<Response<PlayerResetData>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendResetSync>(b"dpp_send_player_reset_sync\0")?
        };
        let response = unsafe { send(self.inner.handle, index, timeout_ms) };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_reset((&response as *const CResetResponse).cast()) }
    }

    pub fn send_change_player_display(
        &self,
        index: u8,
        to_index: u8,
        timeout_ms: u32,
    ) -> Result<Response<()>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendIndexPairSync>(b"dpp_send_change_player_display_sync\0")?
        };
        let response = unsafe { send(self.inner.handle, index, to_index, timeout_ms) };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_empty((&response as *const CEmptyResponse).cast()) }
    }

    pub fn send_get_dc_summary(&self, index: u8, timeout_ms: u32) -> Result<Response<SummaryData>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendIndexSync<CSummaryResponse>>(b"dpp_send_get_dc_summary_sync\0")?
        };
        let response = unsafe { send(self.inner.handle, index, timeout_ms) };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_summary((&response as *const CSummaryResponse).cast()) }
    }

    pub fn send_get_interface_version(
        &self,
        timeout_ms: u32,
    ) -> Result<Response<InterfaceVersionData>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner.api.symbol::<SendNoArgSync<CInterfaceResponse>>(
                b"dpp_send_get_interface_version_sync\0",
            )?
        };
        let response = unsafe { send(self.inner.handle, timeout_ms) };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_interface((&response as *const CInterfaceResponse).cast()) }
    }

    pub fn send_get_controller_state(
        &self,
        index: u8,
        timeout_ms: u32,
    ) -> Result<Response<ControllerState>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendIndexSync<CControllerResponse>>(
                    b"dpp_send_get_controller_state_sync\0",
                )?
        };
        let response = unsafe { send(self.inner.handle, index, timeout_ms) };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_controller((&response as *const CControllerResponse).cast()) }
    }

    pub fn send_refresh_gamepad(&self, index: u8, timeout_ms: u32) -> Result<Response<()>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendIndexSync<CEmptyResponse>>(b"dpp_send_refresh_gamepad_sync\0")?
        };
        let response = unsafe { send(self.inner.handle, index, timeout_ms) };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_empty((&response as *const CEmptyResponse).cast()) }
    }

    pub fn send_get_connected_gamepads(&self, timeout_ms: u32) -> Result<Response<GamepadsData>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner.api.symbol::<SendNoArgSync<CGamepadsResponse>>(
                b"dpp_send_get_connected_gamepads_sync\0",
            )?
        };
        let response = unsafe { send(self.inner.handle, timeout_ms) };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_gamepads((&response as *const CGamepadsResponse).cast()) }
    }

    pub fn send_raw_sync(
        &self,
        command: u8,
        payload: &[u8],
        timeout_ms: u32,
    ) -> Result<Response<RawData>> {
        let _guard = self.lock()?;
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendRawSync>(b"dpp_send_raw_sync\0")?
        };
        let response = unsafe {
            send(
                self.inner.handle,
                command,
                payload.as_ptr(),
                payload.len(),
                timeout_ms,
            )
        };
        self.inner.api.check_status(response.status)?;
        unsafe { copy_raw((&response as *const CRawResponse).cast()) }
    }

    fn begin_async<T>(
        &self,
        convert: Option<Converter<T>>,
        send: impl FnOnce(*mut c_void, *mut u64) -> i32,
    ) -> Result<PendingCommand<T>> {
        let _guard = self.lock()?;
        let (sender, response) = mpsc::channel();
        let context = Box::new(AsyncContext {
            sender,
            api: self.inner.api.clone(),
            owner: self.inner.clone(),
            convert,
        });
        let context = Box::into_raw(context);
        let mut id = 0;
        let status = send(context.cast(), &mut id);
        if status != Status::Ok as i32 {
            unsafe { drop(Box::from_raw(context)) };
            self.inner.api.check_status(status)?;
        }
        Ok(PendingCommand { id, response })
    }

    pub fn send_raw(
        &self,
        command: u8,
        payload: &[u8],
        timeout_ms: u32,
    ) -> Result<PendingCommand<RawData>> {
        let send = unsafe { self.inner.api.symbol::<SendRawAsync>(b"dpp_send_raw\0")? };
        self.begin_async(None, |user_data, id| unsafe {
            send(
                self.inner.handle,
                command,
                payload.as_ptr(),
                payload.len(),
                Some(raw_async_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_maple_async(
        &self,
        packet: &[u8],
        emu: bool,
        timeout_ms: u32,
    ) -> Result<PendingCommand<MapleData>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendMapleAsync>(b"dpp_send_maple\0")?
        };
        self.begin_async(Some(copy_maple_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                packet.as_ptr(),
                packet.len(),
                i32::from(emu),
                Some(maple_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_maple32_async(
        &self,
        packet: &[u32],
        emu: bool,
        timeout_ms: u32,
    ) -> Result<PendingCommand<Maple32Data>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendMaple32Async>(b"dpp_send_maple32\0")?
        };
        self.begin_async(Some(copy_maple32_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                packet.as_ptr(),
                packet.len(),
                i32::from(emu),
                Some(maple32_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_player_reset_async(
        &self,
        index: i8,
        timeout_ms: u32,
    ) -> Result<PendingCommand<PlayerResetData>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendResetAsync>(b"dpp_send_player_reset\0")?
        };
        self.begin_async(Some(copy_reset_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                index,
                Some(reset_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_change_player_display_async(
        &self,
        index: u8,
        to_index: u8,
        timeout_ms: u32,
    ) -> Result<PendingCommand<()>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendIndexPairAsync>(b"dpp_send_change_player_display\0")?
        };
        self.begin_async(Some(copy_empty_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                index,
                to_index,
                Some(empty_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_get_dc_summary_async(
        &self,
        index: u8,
        timeout_ms: u32,
    ) -> Result<PendingCommand<SummaryData>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendIndexAsync<CSummaryResponse>>(b"dpp_send_get_dc_summary\0")?
        };
        self.begin_async(Some(copy_summary_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                index,
                Some(summary_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_get_interface_version_async(
        &self,
        timeout_ms: u32,
    ) -> Result<PendingCommand<InterfaceVersionData>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendNoArgAsync<CInterfaceResponse>>(b"dpp_send_get_interface_version\0")?
        };
        self.begin_async(Some(copy_interface_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                Some(interface_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_get_controller_state_async(
        &self,
        index: u8,
        timeout_ms: u32,
    ) -> Result<PendingCommand<ControllerState>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendIndexAsync<CControllerResponse>>(b"dpp_send_get_controller_state\0")?
        };
        self.begin_async(Some(copy_controller_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                index,
                Some(controller_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_refresh_gamepad_async(
        &self,
        index: u8,
        timeout_ms: u32,
    ) -> Result<PendingCommand<()>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendIndexAsync<CEmptyResponse>>(b"dpp_send_refresh_gamepad\0")?
        };
        self.begin_async(Some(copy_empty_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                index,
                Some(empty_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }

    pub fn send_get_connected_gamepads_async(
        &self,
        timeout_ms: u32,
    ) -> Result<PendingCommand<GamepadsData>> {
        let send = unsafe {
            self.inner
                .api
                .symbol::<SendNoArgAsync<CGamepadsResponse>>(b"dpp_send_get_connected_gamepads\0")?
        };
        self.begin_async(Some(copy_gamepads_ptr), |user_data, id| unsafe {
            send(
                self.inner.handle,
                Some(gamepads_callback),
                user_data,
                timeout_ms,
                id,
            )
        })
    }
}

type SendMapleSync =
    unsafe extern "C" fn(*mut c_void, *const u8, usize, i32, u32) -> CMapleResponse;
type SendMaple32Sync =
    unsafe extern "C" fn(*mut c_void, *const u32, usize, i32, u32) -> CMaple32Response;
type SendResetSync = unsafe extern "C" fn(*mut c_void, i8, u32) -> CResetResponse;
type SendIndexPairSync = unsafe extern "C" fn(*mut c_void, u8, u8, u32) -> CEmptyResponse;
type SendIndexSync<R> = unsafe extern "C" fn(*mut c_void, u8, u32) -> R;
type SendNoArgSync<R> = unsafe extern "C" fn(*mut c_void, u32) -> R;
type SendRawSync = unsafe extern "C" fn(*mut c_void, u8, *const u8, usize, u32) -> CRawResponse;
type SendMapleAsync = unsafe extern "C" fn(
    *mut c_void,
    *const u8,
    usize,
    i32,
    Option<MapleCallback>,
    *mut c_void,
    u32,
    *mut u64,
) -> i32;
type SendMaple32Async = unsafe extern "C" fn(
    *mut c_void,
    *const u32,
    usize,
    i32,
    Option<Maple32Callback>,
    *mut c_void,
    u32,
    *mut u64,
) -> i32;
type SendResetAsync =
    unsafe extern "C" fn(*mut c_void, i8, Option<ResetCallback>, *mut c_void, u32, *mut u64) -> i32;
type SendIndexPairAsync = unsafe extern "C" fn(
    *mut c_void,
    u8,
    u8,
    Option<EmptyCallback>,
    *mut c_void,
    u32,
    *mut u64,
) -> i32;
type SendIndexAsync<R> = unsafe extern "C" fn(
    *mut c_void,
    u8,
    Option<unsafe extern "C" fn(i32, *const R, *mut c_void)>,
    *mut c_void,
    u32,
    *mut u64,
) -> i32;
type SendNoArgAsync<R> = unsafe extern "C" fn(
    *mut c_void,
    Option<unsafe extern "C" fn(i32, *const R, *mut c_void)>,
    *mut c_void,
    u32,
    *mut u64,
) -> i32;
type SendRawAsync = unsafe extern "C" fn(
    *mut c_void,
    u8,
    *const u8,
    usize,
    Option<RawAsyncCallback>,
    *mut c_void,
    u32,
    *mut u64,
) -> i32;

struct AsyncContext<T> {
    sender: Sender<Result<Response<T>>>,
    api: Arc<NativeApi>,
    owner: Arc<DeviceInner>,
    convert: Option<Converter<T>>,
}

unsafe fn complete_async<T>(status: i32, response: *const c_void, user_data: *mut c_void) {
    let context = Box::from_raw(user_data.cast::<AsyncContext<T>>());
    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        context.api.check_status(status)?;
        let converter = context
            .convert
            .ok_or_else(|| DppError::new(None, "Missing response converter"))?;
        if response.is_null() {
            return Err(DppError::new(
                None,
                "Native callback returned a null response",
            ));
        }
        converter(response)
    }))
    .unwrap_or_else(|_| Err(DppError::new(None, "Panic while copying native response")));
    let _ = context.sender.send(result);
    drop(context.owner);
}

macro_rules! make_typed_callback {
    ($name:ident, $response:ty, $data:ty) => {
        unsafe extern "C" fn $name(
            status: i32,
            response: *const $response,
            user_data: *mut c_void,
        ) {
            complete_async::<$data>(status, response.cast(), user_data);
        }
    };
}

make_typed_callback!(maple_callback, CMapleResponse, MapleData);
make_typed_callback!(maple32_callback, CMaple32Response, Maple32Data);
make_typed_callback!(reset_callback, CResetResponse, PlayerResetData);
make_typed_callback!(empty_callback, CEmptyResponse, ());
make_typed_callback!(summary_callback, CSummaryResponse, SummaryData);
make_typed_callback!(interface_callback, CInterfaceResponse, InterfaceVersionData);
make_typed_callback!(controller_callback, CControllerResponse, ControllerState);
make_typed_callback!(gamepads_callback, CGamepadsResponse, GamepadsData);

unsafe extern "C" fn raw_async_callback(
    command: i16,
    payload: *const u8,
    size: usize,
    user_data: *mut c_void,
) {
    let context = Box::from_raw(user_data.cast::<AsyncContext<RawData>>());
    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        if size > 0 && payload.is_null() {
            return Err(DppError::new(
                None,
                "Native callback returned a null raw payload",
            ));
        }
        let bytes = if size == 0 {
            Vec::new()
        } else {
            std::slice::from_raw_parts(payload, size).to_vec()
        };
        Ok(Response {
            command,
            data: Some(RawData { payload: bytes }),
        })
    }))
    .unwrap_or_else(|_| {
        Err(DppError::new(
            None,
            "Panic while copying native raw response",
        ))
    });
    let _ = context.sender.send(result);
    drop(context.owner);
}

unsafe extern "C" fn disconnect_callback(reason: *const c_char, user_data: *mut c_void) {
    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let context = &*user_data.cast::<DisconnectContext>();
        let text = if reason.is_null() {
            String::new()
        } else {
            CStr::from_ptr(reason).to_string_lossy().into_owned()
        };
        (context.callback)(text);
    }));
    let _ = result;
}

unsafe fn copy_slice<T: Copy>(pointer: *const T, count: usize, field: &str) -> Result<Vec<T>> {
    if count == 0 {
        return Ok(Vec::new());
    }
    if pointer.is_null() {
        return Err(DppError::new(
            None,
            format!("Native response has a null {field} pointer"),
        ));
    }
    Ok(std::slice::from_raw_parts(pointer, count).to_vec())
}

unsafe fn copy_maple(pointer: *const c_void) -> Result<Response<MapleData>> {
    let value = &*pointer.cast::<CMapleResponse>();
    Ok(Response {
        command: value.command,
        data: if value.command == Command::Success as i16 {
            Some(MapleData {
                packet: copy_slice(value.packet, value.count, "Maple packet")?,
            })
        } else {
            None
        },
    })
}

unsafe fn copy_maple32(pointer: *const c_void) -> Result<Response<Maple32Data>> {
    let value = &*pointer.cast::<CMaple32Response>();
    Ok(Response {
        command: value.command,
        data: if value.command == Command::Success as i16 {
            Some(Maple32Data {
                packet: copy_slice(value.packet, value.count, "Maple32 packet")?,
            })
        } else {
            None
        },
    })
}

unsafe fn copy_raw(pointer: *const c_void) -> Result<Response<RawData>> {
    let value = &*pointer.cast::<CRawResponse>();
    Ok(Response {
        command: value.command,
        data: Some(RawData {
            payload: copy_slice(value.payload, value.size, "raw payload")?,
        }),
    })
}

unsafe fn copy_reset(pointer: *const c_void) -> Result<Response<PlayerResetData>> {
    let value = &*pointer.cast::<CResetResponse>();
    Ok(Response {
        command: value.command,
        data: (value.command == Command::Success as i16).then_some(PlayerResetData {
            num_reset: value.num_reset,
        }),
    })
}

unsafe fn copy_empty(pointer: *const c_void) -> Result<Response<()>> {
    let value = &*pointer.cast::<CEmptyResponse>();
    Ok(Response {
        command: value.command,
        data: (value.command == Command::Success as i16).then_some(()),
    })
}

unsafe fn copy_summary(pointer: *const c_void) -> Result<Response<SummaryData>> {
    let value = &*pointer.cast::<CSummaryResponse>();
    let data = if value.command == Command::Success as i16 {
        let peripherals = copy_slice(value.peripherals, value.count, "summary peripherals")?;
        let peripherals = peripherals
            .into_iter()
            .map(|peripheral| {
                Ok(SummaryPeripheral {
                    functions: copy_slice(
                        peripheral.functions,
                        peripheral.count,
                        "summary functions",
                    )?
                    .into_iter()
                    .map(|function| SummaryFunction {
                        code: function.code,
                        definition: function.definition,
                    })
                    .collect(),
                })
            })
            .collect::<Result<Vec<_>>>()?;
        Some(SummaryData { peripherals })
    } else {
        None
    };
    Ok(Response {
        command: value.command,
        data,
    })
}

unsafe fn copy_interface(pointer: *const c_void) -> Result<Response<InterfaceVersionData>> {
    let value = &*pointer.cast::<CInterfaceResponse>();
    Ok(Response {
        command: value.command,
        data: (value.command == Command::Success as i16).then_some(InterfaceVersionData {
            major: value.major,
            minor: value.minor,
        }),
    })
}

unsafe fn copy_controller(pointer: *const c_void) -> Result<Response<ControllerState>> {
    let value = &*pointer.cast::<CControllerResponse>();
    let state = &value.state;
    Ok(Response {
        command: value.command,
        data: (value.command == Command::Success as i16).then_some(ControllerState {
            x: state.x,
            y: state.y,
            z: state.z,
            rz: state.rz,
            rx: state.rx,
            ry: state.ry,
            hat: state.hat,
            buttons: state.buttons,
            pad: state.pad,
        }),
    })
}

unsafe fn copy_gamepads(pointer: *const c_void) -> Result<Response<GamepadsData>> {
    let value = &*pointer.cast::<CGamepadsResponse>();
    let data = if value.command == Command::Success as i16 {
        Some(GamepadsData {
            states: [
                GamepadState::try_from(value.states[0])?,
                GamepadState::try_from(value.states[1])?,
                GamepadState::try_from(value.states[2])?,
                GamepadState::try_from(value.states[3])?,
            ],
        })
    } else {
        None
    };
    Ok(Response {
        command: value.command,
        data,
    })
}

unsafe fn copy_maple_ptr(pointer: *const c_void) -> Result<Response<MapleData>> {
    copy_maple(pointer)
}
unsafe fn copy_maple32_ptr(pointer: *const c_void) -> Result<Response<Maple32Data>> {
    copy_maple32(pointer)
}
unsafe fn copy_reset_ptr(pointer: *const c_void) -> Result<Response<PlayerResetData>> {
    copy_reset(pointer)
}
unsafe fn copy_empty_ptr(pointer: *const c_void) -> Result<Response<()>> {
    copy_empty(pointer)
}
unsafe fn copy_summary_ptr(pointer: *const c_void) -> Result<Response<SummaryData>> {
    copy_summary(pointer)
}
unsafe fn copy_interface_ptr(pointer: *const c_void) -> Result<Response<InterfaceVersionData>> {
    copy_interface(pointer)
}
unsafe fn copy_controller_ptr(pointer: *const c_void) -> Result<Response<ControllerState>> {
    copy_controller(pointer)
}
unsafe fn copy_gamepads_ptr(pointer: *const c_void) -> Result<Response<GamepadsData>> {
    copy_gamepads(pointer)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fake_device_sync_and_async_api() {
        assert_eq!(DppDevice::count(Some(&Filter::default())).unwrap(), 1);
        let device = DppDevice::find(None).unwrap();
        assert_eq!(device.serial().unwrap(), "fake");
        assert_eq!(device.version().unwrap(), [1, 2, 3]);
        assert_eq!(device.interface_number().unwrap(), 2);
        assert_eq!(device.ep_in().unwrap(), 0x81);
        assert_eq!(device.ep_out().unwrap(), 1);
        assert_eq!(
            device.send_get_interface_version(1000).unwrap_err().status,
            Some(Status::DeviceError)
        );

        device.connect().unwrap();
        assert!(device.is_connected().unwrap());
        let maple = device.send_maple(&[1, 2, 3, 4], true, 1000).unwrap();
        assert_eq!(maple.data.unwrap().packet, [1, 2, 3, 4]);
        assert_eq!(
            device
                .send_maple32(&[0x12345678], false, 1000)
                .unwrap()
                .data
                .unwrap()
                .packet,
            [0x12345678]
        );
        assert_eq!(
            device
                .send_player_reset(-1, 1000)
                .unwrap()
                .data
                .unwrap()
                .num_reset,
            4
        );
        assert_eq!(
            device
                .send_change_player_display(1, 3, 1000)
                .unwrap()
                .command,
            Command::Success as i16
        );
        assert_eq!(
            device
                .send_get_dc_summary(0, 1000)
                .unwrap()
                .data
                .unwrap()
                .peripherals[0]
                .functions[0],
            SummaryFunction {
                code: 0x12345678,
                definition: 42
            }
        );
        assert_eq!(
            device
                .send_get_interface_version(1000)
                .unwrap()
                .data
                .unwrap(),
            InterfaceVersionData { major: 3, minor: 5 }
        );
        let controller = device
            .send_get_controller_state(3, 1000)
            .unwrap()
            .data
            .unwrap();
        assert_eq!(
            (
                controller.x,
                controller.hat,
                controller.buttons,
                controller.pad
            ),
            (1, 8, 513, 7)
        );
        assert!(controller.is_pressed(Button::A));
        assert_eq!(
            device.send_refresh_gamepad(1, 1000).unwrap().command,
            Command::Success as i16
        );
        assert_eq!(
            device
                .send_get_connected_gamepads(1000)
                .unwrap()
                .data
                .unwrap()
                .states,
            [
                GamepadState::Connected,
                GamepadState::NotConnected,
                GamepadState::Unavailable,
                GamepadState::Unavailable
            ]
        );

        assert_eq!(
            device
                .send_raw_sync(b'Z', &[9], 1000)
                .unwrap()
                .data
                .unwrap()
                .payload,
            [9]
        );
        let raw_timeout = device.send_raw_sync(b'0', &[0xff], 5).unwrap();
        assert_eq!(raw_timeout.command, Command::Timeout as i16);
        assert_eq!(raw_timeout.data.unwrap().payload, []);

        let maple_async = device.send_maple_async(&[1, 2, 3, 4], true, 1000).unwrap();
        assert_ne!(maple_async.id, 0);
        assert_eq!(
            maple_async
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .data
                .unwrap()
                .packet,
            [1, 2, 3, 4]
        );
        assert_eq!(
            device
                .send_maple32_async(&[0x12345678], false, 1000)
                .unwrap()
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .data
                .unwrap()
                .packet,
            [0x12345678]
        );
        assert_eq!(
            device
                .send_player_reset_async(-1, 1000)
                .unwrap()
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .data
                .unwrap()
                .num_reset,
            4
        );
        assert_eq!(
            device
                .send_change_player_display_async(1, 3, 1000)
                .unwrap()
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .command,
            Command::Success as i16
        );
        assert_eq!(
            device
                .send_get_dc_summary_async(0, 1000)
                .unwrap()
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .data
                .unwrap()
                .peripherals[0]
                .functions[0],
            SummaryFunction {
                code: 0x12345678,
                definition: 42
            }
        );
        assert_eq!(
            device
                .send_get_interface_version_async(1000)
                .unwrap()
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .data
                .unwrap()
                .minor,
            5
        );
        assert_eq!(
            device
                .send_get_controller_state_async(3, 1000)
                .unwrap()
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .data
                .unwrap()
                .buttons,
            513
        );
        assert_eq!(
            device
                .send_refresh_gamepad_async(1, 1000)
                .unwrap()
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .command,
            Command::Success as i16
        );
        assert_eq!(
            device
                .send_get_connected_gamepads_async(1000)
                .unwrap()
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .data
                .unwrap()
                .states[0],
            GamepadState::Connected
        );
        let raw_async = device.send_raw(b'Z', &[9], 1000).unwrap();
        assert_eq!(
            raw_async
                .wait_timeout(Duration::from_secs(3))
                .unwrap()
                .data
                .unwrap()
                .payload,
            [9]
        );

        device.disconnect().unwrap();
        assert!(!device.is_connected().unwrap());
    }
}

type MapleCallback = unsafe extern "C" fn(i32, *const CMapleResponse, *mut c_void);
type Maple32Callback = unsafe extern "C" fn(i32, *const CMaple32Response, *mut c_void);
type ResetCallback = unsafe extern "C" fn(i32, *const CResetResponse, *mut c_void);
type EmptyCallback = unsafe extern "C" fn(i32, *const CEmptyResponse, *mut c_void);
