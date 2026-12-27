#![allow(clippy::missing_safety_doc)]

use std::cell::RefCell;
use std::ffi::{CStr, CString};
use std::os::raw::{c_char, c_int, c_void};
use std::path::PathBuf;
use std::sync::{Arc, Mutex, OnceLock};

use ruffle_common::duration::FloatDuration;
use ruffle_common::tag_utils::SwfMovie;
use ruffle_core::backend::navigator::{NullExecutor, NullNavigatorBackend};
use ruffle_core::backend::ui::FontDefinition;
use ruffle_core::context::UpdateContext;
use ruffle_core::events::{
    KeyDescriptor, KeyLocation, LogicalKey, MouseButton, NamedKey, PhysicalKey, PlayerEvent,
};
use ruffle_core::external::{ExternalInterfaceProvider, FsCommandProvider, Value as ExtValue};
use ruffle_core::font::{DefaultFont, FontFileData};
use ruffle_core::{HostCallArg, Player, PlayerBuilder};
use ruffle_render::backend::ViewportDimensions;
use ruffle_render_wgpu::backend::{request_adapter_and_device, WgpuRenderBackend};
use ruffle_render_wgpu::descriptors::Descriptors;
use ruffle_render_wgpu::target::TextureTarget;

const ARG_NULL: c_int = 0;
const ARG_BOOL: c_int = 1;
const ARG_NUMBER: c_int = 2;
const ARG_STRING: c_int = 3;

#[repr(C)]
pub struct RuffleVrCustomDrawRegion {
    pub name: [c_char; 64],
    pub x0: f32,
    pub y0: f32,
    pub x1: f32,
    pub y1: f32,
}

pub type RuffleVrExtInterfaceCb = extern "C" fn(
    user_data: *mut c_void,
    method_name: *const c_char,
    method_len: usize,
    args_kinds: *const c_int,
    args_nums: *const f64,
    args_strs: *const *const c_char,
    args_str_lens: *const usize,
    arg_count: usize,
);

pub type RuffleVrLogCb = extern "C" fn(is_error: c_int, msg: *const c_char);

static LOG_CB: Mutex<Option<RuffleVrLogCb>> = Mutex::new(None);

fn vr_log(is_error: bool, msg: &str) {
    if let Ok(guard) = LOG_CB.lock() {
        if let Some(cb) = *guard {
            if let Ok(c) = CString::new(msg) {
                cb(if is_error { 1 } else { 0 }, c.as_ptr());
                return;
            }
        }
    }
    eprintln!("[ruffle_vr{}] {}", if is_error { " ERR" } else { "" }, msg);
}

struct StagedFont {
    name: String,
    is_bold: bool,
    is_italic: bool,
    data: Vec<u8>,
}

struct CachedImport {
    name: String,
    data: Vec<u8>,
}

static STAGED_FONTS: Mutex<Vec<StagedFont>> = Mutex::new(Vec::new());
static DEFAULT_FONT_NAMES: Mutex<Vec<String>> = Mutex::new(Vec::new());
static GLOBAL_IMPORTS: Mutex<Vec<CachedImport>> = Mutex::new(Vec::new());

// Shared Vulkan wgpu descriptors so creating/destroying SWF scenes is instant.
static SHARED_WGPU: OnceLock<Result<Arc<Descriptors>, String>> = OnceLock::new();

fn get_shared_descriptors() -> Result<Arc<Descriptors>, String> {
    SHARED_WGPU
        .get_or_init(|| {
            let instance = wgpu::Instance::new(&wgpu::InstanceDescriptor {
                backends: wgpu::Backends::VULKAN,
                ..Default::default()
            });
            match pollster::block_on(request_adapter_and_device(
                wgpu::Backends::VULKAN,
                &instance,
                None,
                wgpu::PowerPreference::default(),
            )) {
                Ok((adapter, device, queue)) => {
                    vr_log(false, &format!("Initialized Vulkan wgpu adapter: {:?}", adapter.get_info().name));
                    Ok(Arc::new(Descriptors::new(instance, adapter, device, queue)))
                }
                Err(e) => {
                    let msg = format!("request_adapter_and_device(VULKAN) failed: {e:?}");
                    vr_log(true, &msg);
                    Err(msg)
                }
            }
        })
        .clone()
}

struct ExtCallbackSlot {
    cb: Option<RuffleVrExtInterfaceCb>,
    user_data: usize,
}

struct VrExternalInterface {
    slot: Arc<Mutex<ExtCallbackSlot>>,
}

impl ExternalInterfaceProvider for VrExternalInterface {
    fn call_method(
        &self,
        _context: &mut UpdateContext<'_>,
        name: &str,
        args: &[ExtValue],
    ) -> ExtValue {
        let slot = match self.slot.lock() {
            Ok(g) => (g.cb, g.user_data),
            Err(_) => return ExtValue::Null,
        };
        let Some(cb) = slot.0 else {
            return ExtValue::Null;
        };

        let mut kinds: Vec<c_int> = Vec::with_capacity(args.len());
        let mut nums: Vec<f64> = Vec::with_capacity(args.len());
        let mut strings: Vec<CString> = Vec::with_capacity(args.len());
        let mut str_ptrs: Vec<*const c_char> = Vec::with_capacity(args.len());
        let mut str_lens: Vec<usize> = Vec::with_capacity(args.len());

        for a in args {
            match a {
                ExtValue::Bool(b) => {
                    kinds.push(ARG_BOOL);
                    nums.push(if *b { 1.0 } else { 0.0 });
                    strings.push(CString::new("").unwrap());
                    str_ptrs.push(std::ptr::null());
                    str_lens.push(0);
                }
                ExtValue::Number(n) => {
                    kinds.push(ARG_NUMBER);
                    nums.push(*n);
                    strings.push(CString::new("").unwrap());
                    str_ptrs.push(std::ptr::null());
                    str_lens.push(0);
                }
                ExtValue::String(s) => {
                    kinds.push(ARG_STRING);
                    nums.push(0.0);
                    let len = s.len();
                    let cs = CString::new(s.as_str()).unwrap_or_else(|_| CString::new("").unwrap());
                    str_lens.push(len.min(cs.as_bytes().len()));
                    str_ptrs.push(cs.as_ptr());
                    strings.push(cs);
                }
                _ => {
                    kinds.push(ARG_NULL);
                    nums.push(0.0);
                    strings.push(CString::new("").unwrap());
                    str_ptrs.push(std::ptr::null());
                    str_lens.push(0);
                }
            }
        }

        if let Ok(mname) = CString::new(name) {
            cb(
                slot.1 as *mut c_void,
                mname.as_ptr(),
                name.len(),
                kinds.as_ptr(),
                nums.as_ptr(),
                str_ptrs.as_ptr(),
                str_lens.as_ptr(),
                args.len(),
            );
        }
        ExtValue::Null
    }

    fn on_callback_available(&self, _name: &str) {}
    fn get_id(&self) -> Option<String> {
        None
    }
}

struct VrFsCommands;
impl FsCommandProvider for VrFsCommands {
    fn on_fs_command(&self, command: &str, args: &str) -> bool {
        vr_log(false, &format!("fscommand::{command}({args})"));
        true
    }
}

pub struct RuffleVrPlayer {
    player: Arc<Mutex<Player>>,
    executor: RefCell<NullExecutor>,
    ext_slot: Arc<Mutex<ExtCallbackSlot>>,
    width: u32,
    height: u32,
}

unsafe impl Send for RuffleVrPlayer {}
unsafe impl Sync for RuffleVrPlayer {}

unsafe fn utf8_arg<'a>(ptr: *const c_char, len: usize) -> Option<&'a str> {
    if ptr.is_null() {
        return if len == 0 { Some("") } else { None };
    }
    let slice = std::slice::from_raw_parts(ptr as *const u8, len);
    std::str::from_utf8(slice).ok()
}

fn flash_key_to_descriptor(code: c_int) -> Option<KeyDescriptor> {
    let (physical_key, logical_key) = match code {
        8 => (PhysicalKey::Backspace, LogicalKey::Named(NamedKey::Backspace)),
        9 => (PhysicalKey::Tab, LogicalKey::Named(NamedKey::Tab)),
        13 => (PhysicalKey::Enter, LogicalKey::Named(NamedKey::Enter)),
        16 => (PhysicalKey::ShiftLeft, LogicalKey::Named(NamedKey::Shift)),
        17 => (PhysicalKey::ControlLeft, LogicalKey::Named(NamedKey::Control)),
        27 => (PhysicalKey::Escape, LogicalKey::Named(NamedKey::Escape)),
        32 => (PhysicalKey::Space, LogicalKey::Character(' ')),
        33 => (PhysicalKey::PageUp, LogicalKey::Named(NamedKey::PageUp)),
        34 => (PhysicalKey::PageDown, LogicalKey::Named(NamedKey::PageDown)),
        35 => (PhysicalKey::End, LogicalKey::Named(NamedKey::End)),
        36 => (PhysicalKey::Home, LogicalKey::Named(NamedKey::Home)),
        37 => (PhysicalKey::ArrowLeft, LogicalKey::Named(NamedKey::ArrowLeft)),
        38 => (PhysicalKey::ArrowUp, LogicalKey::Named(NamedKey::ArrowUp)),
        39 => (PhysicalKey::ArrowRight, LogicalKey::Named(NamedKey::ArrowRight)),
        40 => (PhysicalKey::ArrowDown, LogicalKey::Named(NamedKey::ArrowDown)),
        46 => (PhysicalKey::Delete, LogicalKey::Named(NamedKey::Delete)),
        112 => (PhysicalKey::F1, LogicalKey::Named(NamedKey::F1)),
        113 => (PhysicalKey::F2, LogicalKey::Named(NamedKey::F2)),
        114 => (PhysicalKey::F3, LogicalKey::Named(NamedKey::F3)),
        115 => (PhysicalKey::F4, LogicalKey::Named(NamedKey::F4)),
        116 => (PhysicalKey::F5, LogicalKey::Named(NamedKey::F5)),
        117 => (PhysicalKey::F6, LogicalKey::Named(NamedKey::F6)),
        122 => (PhysicalKey::F11, LogicalKey::Named(NamedKey::F11)),
        123 => (PhysicalKey::F12, LogicalKey::Named(NamedKey::F12)),
        _ => return None,
    };
    Some(KeyDescriptor {
        physical_key,
        logical_key,
        key_location: KeyLocation::Standard,
    })
}

#[no_mangle]
pub extern "C" fn ruffle_vr_init() -> c_int {
    let _ = tracing_subscriber::fmt()
        .with_env_filter("warn")
        .with_ansi(false)
        .try_init();
    match get_shared_descriptors() {
        Ok(_) => 1,
        Err(_) => 0,
    }
}

#[no_mangle]
pub extern "C" fn ruffle_vr_set_log_cb(cb: Option<RuffleVrLogCb>) {
    if let Ok(mut g) = LOG_CB.lock() {
        *g = cb;
    }
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_stage_device_font(
    name_ptr: *const c_char,
    name_len: usize,
    data_ptr: *const u8,
    data_len: usize,
    is_bold: c_int,
    is_italic: c_int,
) -> c_int {
    if name_ptr.is_null() || data_ptr.is_null() || name_len == 0 || data_len == 0 {
        return 0;
    }
    let Some(name) = utf8_arg(name_ptr, name_len) else {
        return 0;
    };
    let data = std::slice::from_raw_parts(data_ptr, data_len).to_vec();
    if let Ok(mut list) = STAGED_FONTS.lock() {
        if let Some(existing) = list
            .iter_mut()
            .find(|f| f.name == name && f.is_bold == (is_bold != 0) && f.is_italic == (is_italic != 0))
        {
            existing.data = data;
        } else {
            list.push(StagedFont {
                name: name.to_string(),
                is_bold: is_bold != 0,
                is_italic: is_italic != 0,
                data,
            });
        }
        return 1;
    }
    0
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_set_default_fonts(csv_ptr: *const c_char, len: usize) {
    let Some(csv) = utf8_arg(csv_ptr, len) else {
        return;
    };
    let names: Vec<String> = csv
        .split(',')
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .map(|s| s.to_string())
        .collect();
    if let Ok(mut g) = DEFAULT_FONT_NAMES.lock() {
        *g = names;
    }
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_cache_import_global(
    name_ptr: *const c_char,
    name_len: usize,
    data_ptr: *const u8,
    data_len: usize,
) -> c_int {
    if name_ptr.is_null() || data_ptr.is_null() || name_len == 0 || data_len < 8 {
        return 0;
    }
    let Some(name) = utf8_arg(name_ptr, name_len) else {
        return 0;
    };
    let data = std::slice::from_raw_parts(data_ptr, data_len).to_vec();
    if let Ok(mut list) = GLOBAL_IMPORTS.lock() {
        if let Some(existing) = list.iter_mut().find(|e| e.name == name) {
            existing.data = data;
        } else {
            list.push(CachedImport {
                name: name.to_string(),
                data,
            });
        }
        return 1;
    }
    0
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_cache_import(
    raw: *mut RuffleVrPlayer,
    name_ptr: *const c_char,
    name_len: usize,
    data_ptr: *const u8,
    data_len: usize,
) -> c_int {
    let Some(handle) = raw.as_ref() else {
        return 0;
    };
    if name_ptr.is_null() || data_ptr.is_null() || name_len == 0 || data_len < 8 {
        return 0;
    }
    let Some(name) = utf8_arg(name_ptr, name_len) else {
        return 0;
    };
    let bytes = std::slice::from_raw_parts(data_ptr, data_len);
    let Ok(movie) = SwfMovie::from_data(bytes, format!("file://{name}"), None) else {
        return -1;
    };
    let movie = Arc::new(movie);
    let Ok(mut p) = handle.player.lock() else {
        return -2;
    };
    p.mutate_with_update_context(|uc| {
        uc.library.cache_import(name.to_string(), &movie);
    });
    1
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_create(
    width: c_int,
    height: c_int,
    data: *const u8,
    len: usize,
    movie_url_c: *const c_char,
    base_path_c: *const c_char,
) -> *mut RuffleVrPlayer {
    if data.is_null() || len < 8 {
        return std::ptr::null_mut();
    }
    let descriptors = match get_shared_descriptors() {
        Ok(d) => d,
        Err(_) => return std::ptr::null_mut(),
    };

    let w = width.max(1) as u32;
    let h = height.max(1) as u32;
    let target = match TextureTarget::new(&descriptors.device, (w, h)) {
        Ok(t) => t,
        Err(e) => {
            vr_log(true, &format!("TextureTarget::new failed: {e:?}"));
            return std::ptr::null_mut();
        }
    };
    let backend = match WgpuRenderBackend::new(descriptors, target) {
        Ok(b) => b,
        Err(e) => {
            vr_log(true, &format!("WgpuRenderBackend::new failed: {e:?}"));
            return std::ptr::null_mut();
        }
    };

    let url = if movie_url_c.is_null() {
        "file://mcle.swf".to_string()
    } else {
        CStr::from_ptr(movie_url_c)
            .to_str()
            .unwrap_or("file://mcle.swf")
            .to_string()
    };

    let bytes = std::slice::from_raw_parts(data, len).to_vec();
    let movie = match SwfMovie::from_data(&bytes, url.clone(), None) {
        Ok(m) => m,
        Err(e) => {
            vr_log(true, &format!("SwfMovie::from_data({url}) failed: {e:?}"));
            return std::ptr::null_mut();
        }
    };

    let executor = NullExecutor::new();
    let base_path = if base_path_c.is_null() {
        std::env::temp_dir()
    } else {
        PathBuf::from(CStr::from_ptr(base_path_c).to_str().unwrap_or("."))
    };
    let navigator = match NullNavigatorBackend::with_base_path(&base_path, &executor) {
        Ok(n) => n,
        Err(e) => {
            vr_log(true, &format!("NullNavigatorBackend::with_base_path failed: {e:?}"));
            return std::ptr::null_mut();
        }
    };

    let ext_slot = Arc::new(Mutex::new(ExtCallbackSlot {
        cb: None,
        user_data: 0,
    }));

    let player = PlayerBuilder::new()
        .with_renderer(backend)
        .with_navigator(navigator)
        .with_movie(movie)
        .with_autoplay(true)
        .with_external_interface(Box::new(VrExternalInterface {
            slot: ext_slot.clone(),
        }))
        .with_fs_commands(Box::new(VrFsCommands))
        .with_viewport_dimensions(w, h, 1.0)
        .build();

    let mut executor = executor;
    if let Ok(mut p) = player.lock() {
        p.set_window_mode("transparent");
        // Suppress Ruffle's auto-drawn yellow accessibility focus rectangle; LCE SWFs draw their own focus outlines.
        p.set_suppress_auto_highlight(true);
        // Stage device fonts BEFORE preload so AS3 text layout finds them immediately.
        if let Ok(fonts) = STAGED_FONTS.lock() {
            for f in fonts.iter() {
                p.register_device_font(FontDefinition::FontFile {
                    name: f.name.clone(),
                    is_bold: f.is_bold,
                    is_italic: f.is_italic,
                    data: FontFileData::new(f.data.clone()),
                    index: 0,
                });
            }
        }
        if let Ok(defaults) = DEFAULT_FONT_NAMES.lock() {
            if !defaults.is_empty() {
                p.set_default_font(DefaultFont::Sans, defaults.clone());
                p.set_default_font(DefaultFont::Serif, defaults.clone());
                p.set_default_font(DefaultFont::Typewriter, defaults.clone());
            }
        }
        // Cache global skin/library SWF imports before root movie preload.
        if let Ok(imports) = GLOBAL_IMPORTS.lock() {
            for imp in imports.iter() {
                if let Ok(imp_movie) = SwfMovie::from_data(&imp.data, format!("file://{}", imp.name), None) {
                    let arc = Arc::new(imp_movie);
                    p.mutate_with_update_context(|uc| {
                        uc.library.cache_import(imp.name.clone(), &arc);
                    });
                }
            }
        }
    }

    // Drive preload + executor (lock released before executor.run() to avoid deadlock).
    {
        use ruffle_core::limits::ExecutionLimit;
        let mut limit = ExecutionLimit::none();
        for _ in 0..512 {
            let done = player.lock().map(|mut p| p.preload(&mut limit)).unwrap_or(true);
            executor.run();
            if done {
                break;
            }
        }
    }

    // Fire FocusGained and advance initial frames so AS3 document class constructors
    // and stage children (Button1..Button6, MainPanel, etc.) exist BEFORE UIScene
    // calls mapElementsAndNames() and init().
    if let Ok(mut p) = player.lock() {
        p.set_is_playing(true);
        p.handle_event(PlayerEvent::FocusGained);
    }
    executor.run();
    for _ in 0..4 {
        if let Ok(mut p) = player.lock() {
            p.run_frame();
        }
        executor.run();
    }

    Box::into_raw(Box::new(RuffleVrPlayer {
        player,
        executor: RefCell::new(executor),
        ext_slot,
        width: w,
        height: h,
    }))
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_destroy(raw: *mut RuffleVrPlayer) {
    if !raw.is_null() {
        drop(Box::from_raw(raw));
    }
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_set_ext_interface_cb(
    raw: *mut RuffleVrPlayer,
    cb: Option<RuffleVrExtInterfaceCb>,
    user_data: *mut c_void,
) {
    let Some(handle) = raw.as_ref() else {
        return;
    };
    if let Ok(mut g) = handle.ext_slot.lock() {
        g.cb = cb;
        g.user_data = user_data as usize;
    }
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_set_viewport(
    raw: *mut RuffleVrPlayer,
    width: c_int,
    height: c_int,
) {
    let Some(handle) = raw.as_mut() else {
        return;
    };
    let w = width.max(1) as u32;
    let h = height.max(1) as u32;
    handle.width = w;
    handle.height = h;
    if let Ok(mut p) = handle.player.lock() {
        p.set_viewport_dimensions(ViewportDimensions {
            width: w,
            height: h,
            scale_factor: 1.0,
        });
    }
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_movie_width(raw: *mut RuffleVrPlayer) -> c_int {
    let Some(handle) = raw.as_ref() else {
        return 0;
    };
    handle
        .player
        .lock()
        .map(|mut p| p.movie_width() as c_int)
        .unwrap_or(handle.width as c_int)
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_movie_height(raw: *mut RuffleVrPlayer) -> c_int {
    let Some(handle) = raw.as_ref() else {
        return 0;
    };
    handle
        .player
        .lock()
        .map(|mut p| p.movie_height() as c_int)
        .unwrap_or(handle.height as c_int)
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_current_frame(raw: *mut RuffleVrPlayer) -> c_int {
    let Some(handle) = raw.as_ref() else {
        return -1;
    };
    handle
        .player
        .lock()
        .ok()
        .and_then(|p| p.current_frame().map(|n| n as c_int))
        .unwrap_or(-1)
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_frame_rate(raw: *mut RuffleVrPlayer) -> f32 {
    let Some(handle) = raw.as_ref() else {
        return 60.0;
    };
    handle
        .player
        .lock()
        .ok()
        .map(|p| p.frame_rate() as f32)
        .unwrap_or(60.0)
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_tick(raw: *mut RuffleVrPlayer, dt_seconds: f32) {
    let Some(handle) = raw.as_ref() else {
        return;
    };
    handle.executor.borrow_mut().run();
    if let Ok(mut p) = handle.player.lock() {
        p.tick(FloatDuration::from_secs(dt_seconds.max(0.0) as f64));
    }
    handle.executor.borrow_mut().run();
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_render(
    raw: *mut RuffleVrPlayer,
    out_rgba: *mut u8,
    out_cap: usize,
    out_w: *mut c_int,
    out_h: *mut c_int,
) -> c_int {
    let Some(handle) = raw.as_ref() else {
        return 0;
    };
    if out_rgba.is_null() {
        return 0;
    }
    let Ok(mut p) = handle.player.lock() else {
        return 0;
    };
    p.render();
    let renderer: &mut dyn std::any::Any = p.renderer_mut();
    let Some(backend) = renderer.downcast_mut::<WgpuRenderBackend<TextureTarget>>() else {
        return 0;
    };
    let Some(img) = backend.capture_frame() else {
        return 0;
    };
    let w = img.width() as usize;
    let h = img.height() as usize;
    let need = w * h * 4;
    if out_cap < need {
        return 0;
    }
    let raw_bytes = img.into_raw();
    if raw_bytes.len() < need {
        return 0;
    }
    std::ptr::copy_nonoverlapping(raw_bytes.as_ptr(), out_rgba, need);
    if !out_w.is_null() {
        *out_w = w as c_int;
    }
    if !out_h.is_null() {
        *out_h = h as c_int;
    }
    1
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_call_method(
    raw: *mut RuffleVrPlayer,
    path_ptr: *const c_char,
    path_len: usize,
    method_ptr: *const c_char,
    method_len: usize,
    kinds: *const c_int,
    nums: *const f64,
    strs: *const *const c_char,
    str_lens: *const usize,
    argc: usize,
) -> c_int {
    if raw.is_null() || method_ptr.is_null() || method_len == 0 {
        return 0;
    }
    let Some(handle) = raw.as_ref() else {
        return 0;
    };
    let Some(path) = utf8_arg(path_ptr, path_len) else {
        return 0;
    };
    let Some(method) = utf8_arg(method_ptr, method_len) else {
        return 0;
    };
    let mut args = Vec::with_capacity(argc);
    for i in 0..argc {
        let kind = if kinds.is_null() { ARG_NUMBER } else { *kinds.add(i) };
        let num = if nums.is_null() { 0.0 } else { *nums.add(i) };
        args.push(match kind {
            ARG_BOOL => HostCallArg::Bool(num != 0.0),
            ARG_STRING => {
                if strs.is_null() || str_lens.is_null() {
                    return 0;
                }
                let Some(s) = utf8_arg(*strs.add(i), *str_lens.add(i)) else {
                    return 0;
                };
                HostCallArg::Str(s.to_string())
            }
            _ => HostCallArg::Number(num),
        });
    }
    let Ok(mut p) = handle.player.lock() else {
        return -1;
    };
    let status = p.call_method_on_child_path(path, method, &args);
    if status.starts_with("ok:") {
        1
    } else {
        vr_log(true, &format!("call_method FAIL path='{path}' method='{method}' -> {status}"));
        -2
    }
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_call_method_string(
    raw: *mut RuffleVrPlayer,
    path_ptr: *const c_char,
    path_len: usize,
    method_ptr: *const c_char,
    method_len: usize,
    out_utf8: *mut c_char,
    out_cap: usize,
) -> c_int {
    if raw.is_null() || method_ptr.is_null() || method_len == 0 || out_utf8.is_null() || out_cap == 0 {
        return -3;
    }
    let Some(handle) = raw.as_ref() else {
        return -3;
    };
    let Some(path) = utf8_arg(path_ptr, path_len) else {
        return -3;
    };
    let Some(method) = utf8_arg(method_ptr, method_len) else {
        return -3;
    };
    let Ok(mut p) = handle.player.lock() else {
        return -1;
    };
    let (_status, text) = p.call_method_on_child_path_string(path, method, &[]);
    let Some(text) = text else {
        return -2;
    };
    let mut n = text.len().min(out_cap - 1);
    while !text.is_char_boundary(n) {
        n -= 1;
    }
    std::ptr::copy_nonoverlapping(text.as_ptr(), out_utf8 as *mut u8, n);
    *out_utf8.add(n) = 0;
    n as c_int
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_set_visible(
    raw: *mut RuffleVrPlayer,
    path_ptr: *const c_char,
    path_len: usize,
    visible: c_int,
) -> c_int {
    let Some(handle) = raw.as_ref() else {
        return 0;
    };
    let Some(path) = utf8_arg(path_ptr, path_len) else {
        return 0;
    };
    let Ok(mut p) = handle.player.lock() else {
        return -1;
    };
    if p.set_child_path_visible(path, visible != 0) {
        return 1;
    }
    // Also try recursive search by display object name (e.g. iggy_Splash inside nested clip).
    use ruffle_core::focus_tracker::{TDisplayObject, TDisplayObjectContainer};
    let found = p.mutate_with_update_context(|context| {
        let Some(root) = context.stage.root_clip() else {
            return false;
        };
        let mut stack = vec![root];
        let mut any = false;
        while let Some(node) = stack.pop() {
            if let Some(n) = node.name() {
                if n.to_utf8_lossy() == path {
                    node.set_visible(context, visible != 0);
                    any = true;
                }
            }
            if let Some(container) = node.as_container() {
                for child in container.iter_render_list() {
                    stack.push(child);
                }
            }
        }
        any
    });
    if found { 1 } else { 0 }
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_get_rect(
    raw: *mut RuffleVrPlayer,
    path_ptr: *const c_char,
    path_len: usize,
    out_xywh: *mut f32,
) -> c_int {
    if out_xywh.is_null() {
        return 0;
    }
    let Some(handle) = raw.as_ref() else {
        return 0;
    };
    let Some(path) = utf8_arg(path_ptr, path_len) else {
        return 0;
    };
    let Ok(mut p) = handle.player.lock() else {
        return -1;
    };
    let Some(rect) = p.child_path_rect(path) else {
        return 0;
    };
    for (i, v) in rect.iter().enumerate() {
        *out_xywh.add(i) = *v as f32;
    }
    1
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_custom_draw_regions(
    raw: *mut RuffleVrPlayer,
    out_regions: *mut RuffleVrCustomDrawRegion,
    max_regions: usize,
) -> c_int {
    let Some(handle) = raw.as_ref() else {
        return 0;
    };
    let Ok(mut p) = handle.player.lock() else {
        return -1;
    };
    let regions = p.custom_draw_regions();
    if !out_regions.is_null() {
        for (i, (name, rect)) in regions.iter().take(max_regions).enumerate() {
            let slot = &mut *out_regions.add(i);
            slot.name = [0; 64];
            let bytes = name.as_bytes();
            let n = bytes.len().min(63);
            for j in 0..n {
                slot.name[j] = bytes[j] as c_char;
            }
            slot.x0 = rect[0] as f32;
            slot.y0 = rect[1] as f32;
            slot.x1 = rect[2] as f32;
            slot.y1 = rect[3] as f32;
        }
    }
    regions.len() as c_int
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_mouse_move(raw: *mut RuffleVrPlayer, x: f64, y: f64) {
    let Some(handle) = raw.as_ref() else {
        return;
    };
    if let Ok(mut p) = handle.player.lock() {
        p.mouse_move_stage(x, y);
    }
    handle.executor.borrow_mut().run();
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_mouse_button(
    raw: *mut RuffleVrPlayer,
    x: f64,
    y: f64,
    button: c_int,
    down: c_int,
) {
    let Some(handle) = raw.as_ref() else {
        return;
    };
    let btn = match button {
        1 => MouseButton::Right,
        2 => MouseButton::Middle,
        _ => MouseButton::Left,
    };
    if let Ok(mut p) = handle.player.lock() {
        let ev = if down != 0 {
            PlayerEvent::MouseDown { x, y, button: btn, index: None }
        } else {
            PlayerEvent::MouseUp { x, y, button: btn }
        };
        p.handle_event(ev);
    }
    handle.executor.borrow_mut().run();
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_mouse_wheel(raw: *mut RuffleVrPlayer, delta: c_int) {
    let Some(handle) = raw.as_ref() else {
        return;
    };
    if let Ok(mut p) = handle.player.lock() {
        p.handle_event(PlayerEvent::MouseWheel {
            delta: ruffle_core::events::MouseWheelDelta::Lines(delta as f64),
        });
    }
    handle.executor.borrow_mut().run();
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_key(
    raw: *mut RuffleVrPlayer,
    flash_keycode: c_int,
    down: c_int,
) {
    let Some(handle) = raw.as_ref() else {
        return;
    };
    let Some(key) = flash_key_to_descriptor(flash_keycode) else {
        return;
    };
    if let Ok(mut p) = handle.player.lock() {
        p.handle_event(if down != 0 {
            PlayerEvent::KeyDown { key }
        } else {
            PlayerEvent::KeyUp { key }
        });
    }
    handle.executor.borrow_mut().run();
}

#[no_mangle]
pub unsafe extern "C" fn ruffle_vr_player_char(raw: *mut RuffleVrPlayer, codepoint: u32) {
    let Some(handle) = raw.as_ref() else {
        return;
    };
    let Some(ch) = char::from_u32(codepoint) else {
        return;
    };
    if let Ok(mut p) = handle.player.lock() {
        p.handle_event(PlayerEvent::TextInput { codepoint: ch });
    }
    handle.executor.borrow_mut().run();
}
