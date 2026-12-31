//! Single-threaded owner of a Coil runtime attached to the calling thread.
//! The host must keep it attached until drop and not nest another runtime.
use compiler::native_mir::{NativeBody, archive};
use std::collections::HashMap;
use std::ffi::{CStr, CString, c_char, c_void};
use std::ptr::NonNull;

#[link(name = "armature")]
unsafe extern "C" {
    fn coil_runtime_new() -> *mut c_void;
    fn coil_runtime_free(rt: *mut c_void);
    fn coil_handle_release(handle: u64) -> i32;
    fn coil_last_error() -> *const c_char;
    fn armature_compile_v1(
        target: *const c_char, names: *const c_char, input: *const u8, size: i64,
        handler: *const c_char, flags: i64,
    ) -> u64;
    fn armature_compile_debug_v1(
        target: *const c_char, names: *const c_char, input: *const u8, size: i64,
        handler: *const c_char, flags: i64, locations: *const c_char,
    ) -> u64;
    fn armature_compile_typed_v1(
        target: *const c_char, names: *const c_char, input: *const i64, count: i64, flags: i64,
    ) -> u64;
    fn armature_compile_typed_debug_v1(
        target: *const c_char, names: *const c_char, input: *const i64, count: i64,
        flags: i64, locations: *const c_char,
    ) -> u64;
    #[cfg(feature = "leaves")]
    fn armature_compile_typed_text_v1(
        target: *const c_char, names: *const c_char, input: *const i64, count: i64, flags: i64,
    ) -> u64;
    #[cfg(feature = "leaves")]
    fn armature_compile_typed_leaves_v1(
        target: *const c_char, names: *const c_char, input: *const i64, count: i64, flags: i64,
    ) -> u64;
    #[cfg(feature = "leaves")]
    fn armature_leaf_stack_v1(result: u64, index: i64) -> i64;
    #[cfg(feature = "leaves")]
    fn armature_entry_offset_v1(result: u64, index: i64) -> i64;
    fn armature_size_v1(result: u64) -> i64;
    fn armature_error_v1(result: u64) -> *const c_char;
    fn armature_copy_v1(result: u64, output: *mut u8, capacity: i64) -> i64;
}

fn runtime_error() -> String {
    // The error string is thread-local and borrowed until the next call.
    let p = unsafe { coil_last_error() };
    if !p.is_null() {
        let message = unsafe { CStr::from_ptr(p) }.to_string_lossy();
        if !message.is_empty() {
            return message.into_owned();
        }
    }
    "Armature runtime call failed".into()
}

struct Compilation(u64);

impl Drop for Compilation {
    fn drop(&mut self) {
        // Only constructed for a nonzero, owned compilation result.
        unsafe { coil_handle_release(self.0) };
    }
}

pub struct Backend(NonNull<c_void>);

impl Drop for Backend {
    fn drop(&mut self) {
        // NonNull keeps this owner !Send and !Sync.
        unsafe { coil_runtime_free(self.0.as_ptr()) };
    }
}

impl Backend {
    pub fn new() -> Result<Self, String> {
        NonNull::new(unsafe { coil_runtime_new() }).map(Self).ok_or_else(runtime_error)
    }

    /// The caller selects a closed group of trusted compiler bodies.
    /// Format 35 preserves the existing MIR semantics during migration.
    pub fn compile(
        &mut self, bodies: &[NativeBody], ids: &HashMap<String, u32>, scopes: &[common::InlineScope],
        target: &str, handler: &str, optimize: bool, tables: bool,
    ) -> Result<Vec<u8>, String> {
        self.emit(bodies, ids, scopes, target, handler, optimize, tables, None)
    }

    /// Use the same debug table and inline scopes as the MIR producer.
    pub fn compile_debug(
        &mut self, bodies: &[NativeBody], ids: &HashMap<String, u32>, debug: &common::ProgramDebug,
        target: &str, handler: &str, optimize: bool, tables: bool,
    ) -> Result<Vec<u8>, String> {
        let mut rows = Vec::new();
        crate::locations::write(&mut rows, bodies, debug)?;
        let map = CString::new(rows).map_err(|_| "embedded NUL in source map")?;
        self.emit(bodies, ids, &debug.inline_scopes, target, handler, optimize, tables, Some(&map))
    }

    fn arguments(bodies: &[NativeBody], target: &str) -> Result<(CString, CString), String> {
        let mut names = String::new();
        for body in bodies {
            if body.name.is_empty() || body.name.contains(',') {
                return Err(format!("invalid MIR function name {:?}", body.name));
            }
            if !names.is_empty() {
                names.push(',');
            }
            names.push_str(&body.name);
        }
        let string = |s: &str| CString::new(s).map_err(|_| "embedded NUL in argument".to_owned());
        let target = string(target)?;
        let names = string(&names)?;
        Ok((target, names))
    }

    pub fn compile_typed(
        &mut self, bodies: &[NativeBody], debug: Option<&common::ProgramDebug>,
        arch: &str, handler: &str, optimize: bool, tables: bool,
        jobs: u8, imports: &crate::typed::Imports,
    ) -> Result<Vec<u8>, String> {
        imports.check_cleanup(true, tables, arch)?;
        let (target, mut names) = Self::arguments(bodies, arch)?;
        let report = !handler.is_empty();
        if report && (handler.contains([',', '\0', '\n', '\r']) || bodies.iter().any(|b| b.name == handler)) {
            return Err("expected a separate trap reporter symbol".into());
        }
        let group = crate::typed::Group::encode(bodies, debug.is_some(), report, imports, arch, optimize)?;
        if report || !group.imports.is_empty() || !group.generated.is_empty() {
            let mut list = names.into_bytes();
            for name in &group.generated {
                if name == handler || bodies.iter().any(|b| b.name == *name) || group.imports.contains(name) {
                    return Err(format!("symbol conflicts with generated dispatcher {name}"));
                }
                list.push(b',');
                list.extend(name.as_bytes());
            }
            if report {
                list.push(b',');
                list.extend(handler.as_bytes());
            }
            for name in &group.imports {
                if name == handler || bodies.iter().any(|b| b.name == *name) {
                    return Err(format!("symbol conflicts with import {name}"));
                }
                list.push(b',');
                list.extend(name.as_bytes());
            }
            names = CString::new(list).map_err(|_| "invalid import name")?;
        }
        let flags = i64::from(optimize) | (i64::from(tables) << 1)
            | (i64::from(imports.memory) << 2) | (i64::from(jobs) << 16);
        // All exports borrow aligned words synchronously. Map call and trap origins
        // after the encoder has assigned absolute instruction positions.
        let map = if let Some(debug) = debug {
            let mut rows = Vec::new();
            crate::locations::write_mapped(&mut rows, bodies, debug, true, &group.dispatch_sites, |id, dest| {
                let key = (id, dest);
                let site = group.sites.get(&key).copied()
                    .ok_or_else(|| format!("missing source origin for {id}:{dest}"))?;
                let extra = group.extra_sites.get(&key).copied().unwrap_or([0; 3]);
                Ok(std::iter::once(site).chain(extra).filter(|&v| v != 0))
            })?;
            Some(CString::new(rows).map_err(|_| "embedded NUL in source map")?)
        } else {
            None
        };
        self.submit_typed(&target, &names, group, flags, map.as_deref())
    }

    #[cfg(feature = "leaves")]
    pub(crate) fn compile_verified_leaves(
        &mut self, leaves: &[&NativeBody], status: Vec<bool>, arch: &str, optimize: bool,
    ) -> Result<(Vec<u8>, Vec<(i64, i64)>), String> {
        let group = crate::typed::Group::encode_verified_leaves(leaves, status, arch, optimize)?;
        let result = self.package(group, leaves.len(), arch, optimize, true)?;
        let bytes = result.copy_bytes()?;
        let count = leaves.len() as i64;
        let mut entries = Vec::with_capacity(leaves.len());
        for i in 0..count {
            // Keep the compilation alive until all metadata is copied.
            let offset = unsafe { armature_entry_offset_v1(result.0, i) };
            let stack = unsafe { armature_leaf_stack_v1(result.0, i) };
            entries.push((offset, stack));
        }
        // Otherwise an extra function would silently become part of the last leaf.
        if unsafe { armature_entry_offset_v1(result.0, count) } != -1
            || unsafe { armature_leaf_stack_v1(result.0, count) } != -1
        {
            return Err("unexpected extra leaf metadata".into());
        }
        Ok((bytes, entries))
    }

    // Verified package MIR excludes raw memory operations. Only grant
    // memory access when the encoder needs an output buffer or call slot.
    #[cfg(feature = "leaves")]
    fn package_flags(group: &crate::typed::Group, optimize: bool) -> i64 {
        let memory = group.words[3] & crate::typed::FEATURE_MEMORY != 0;
        i64::from(optimize) | (i64::from(memory) << 2)
    }

    #[cfg(feature = "leaves")]
    fn package(
        &mut self, group: crate::typed::Group, count: usize, arch: &str, optimize: bool, independent: bool,
    ) -> Result<Compilation, String> {
        use std::fmt::Write;
        let target = CString::new(arch).map_err(|_| "invalid target")?;
        let mut names = String::new();
        for i in 0..count {
            if i != 0 { names.push(','); }
            write!(names, "leaf_{i}").unwrap();
        }
        let names = CString::new(names).map_err(|_| "invalid group names")?;
        let compile = if independent { armature_compile_typed_leaves_v1 } else { armature_compile_typed_text_v1 };
        // The export borrows all three inputs only during this call.
        let handle = unsafe {
            compile(
                target.as_ptr(), names.as_ptr(), group.words.as_ptr(), group.words.len() as i64,
                Self::package_flags(&group, optimize),
            )
        };
        Self::result(handle)
    }

    /// Keep the result alive until both its machine code and its entry
    /// offsets have been copied. No address in the host is bound here.
    #[cfg(feature = "leaves")]
    pub(crate) fn compile_text(
        &mut self, group: crate::typed::Group, count: usize, arch: &str, optimize: bool,
    ) -> Result<(Vec<u8>, Vec<usize>), String> {
        let result = self.package(group, count, arch, optimize, false)?;
        let bytes = result.copy_bytes()?;
        let mut offsets = Vec::with_capacity(count);
        for i in 0..count {
            let raw = unsafe { armature_entry_offset_v1(result.0, i as i64) };
            let offset = usize::try_from(raw).map_err(|_| format!("missing text entry {i}"))?;
            if offset >= bytes.len() || offset % 16 != 0
                || offsets.last().is_some_and(|&last| last >= offset)
            {
                return Err(format!("invalid text entry {i} at {offset}"));
            }
            offsets.push(offset);
        }
        Ok((bytes, offsets))
    }

    fn submit_typed(
        &mut self, target: &CStr, names: &CStr, group: crate::typed::Group, flags: i64, map: Option<&CStr>,
    ) -> Result<Vec<u8>, String> {
        let words = group.words.as_ptr();
        let count = group.words.len() as i64;
        let handle = if let Some(map) = map {
            unsafe {
                armature_compile_typed_debug_v1(
                    target.as_ptr(), names.as_ptr(), words, count, flags, map.as_ptr(),
                )
            }
        } else {
            unsafe { armature_compile_typed_v1(target.as_ptr(), names.as_ptr(), words, count, flags) }
        };
        drop(group);
        self.collect(handle)
    }

    fn emit(
        &mut self, bodies: &[NativeBody], ids: &HashMap<String, u32>, scopes: &[common::InlineScope],
        target: &str, handler: &str, optimize: bool, tables: bool, locations: Option<&CStr>,
    ) -> Result<Vec<u8>, String> {
        let (target, names) = Self::arguments(bodies, target)?;
        let handler = CString::new(handler).map_err(|_| "embedded NUL in handler")?;
        let section = archive::encode(bodies, ids, scopes);
        let flags = i64::from(optimize) | (i64::from(tables) << 1);
        // All input buffers live until the call returns. No export retains them.
        let handle = unsafe {
            match locations {
                Some(map) => armature_compile_debug_v1(
                    target.as_ptr(), names.as_ptr(), section.as_ptr(), section.len() as i64,
                    handler.as_ptr(), flags, map.as_ptr(),
                ),
                None => armature_compile_v1(
                    target.as_ptr(), names.as_ptr(), section.as_ptr(), section.len() as i64,
                    handler.as_ptr(), flags,
                ),
            }
        };
        drop(section);
        self.collect(handle)
    }

    fn collect(&mut self, handle: u64) -> Result<Vec<u8>, String> {
        Self::result(handle)?.copy_bytes()
    }

    fn result(handle: u64) -> Result<Compilation, String> {
        if handle == 0 { Err(runtime_error()) } else { Ok(Compilation(handle)) }
    }
}

impl Compilation {
    fn copy_bytes(&self) -> Result<Vec<u8>, String> {
        let size = unsafe { armature_size_v1(self.0) };
        if size <= 0 {
            let error = unsafe { armature_error_v1(self.0) };
            if !error.is_null() {
                let message = unsafe { CStr::from_ptr(error) }.to_string_lossy();
                if !message.is_empty() {
                    return Err(message.into_owned());
                }
            }
            return Err(runtime_error());
        }
        let mut bytes = Vec::with_capacity(size as usize);
        // The export initializes exactly size bytes on success. A short copy
        // leaves the vector length at zero, even on an embedding failure.
        unsafe {
            if armature_copy_v1(self.0, bytes.as_mut_ptr(), size) != size {
                return Err(runtime_error());
            }
            bytes.set_len(size as usize);
        }
        Ok(bytes)
    }
}
