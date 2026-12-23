// <wtl> project: xegfx | author: watchthelight </wtl>
// Host test for the export guard of translator/wrapper/src/lib.rs. run.sh cuts the lines between "guard: begin" and
// "guard: end" out of lib.rs and includes them below, so the guard that is tested is the one the library has.
// The thread-local settings are copies of the two in lib.rs that a failed call must not leave behind.
#![allow(dead_code)]
use std::os::raw::c_char;
use std::ffi::CStr;
const NVMTL_TG_MAX: usize = 32;
thread_local! {
    static TG_LEN: std::cell::RefCell<[u32; NVMTL_TG_MAX]> = const { std::cell::RefCell::new([0; NVMTL_TG_MAX]) };
}
thread_local! { static RSC: std::cell::Cell<u32> = const { std::cell::Cell::new(0) }; }

include!(env!("GUARD_REGION"));

extern "C" fn forced_panic(err: *mut c_char, err_len: usize) -> i32 { guarded!(-1, err, err_len, { panic!("forced for the test") }) }
extern "C" fn formatted_panic(err: *mut c_char, err_len: usize) -> i32 { guarded!(-1, err, err_len, { panic!("{} {}", "formatted", 7) }) }
extern "C" fn no_panic(err: *mut c_char, err_len: usize) -> i32 { guarded!(-1, err, err_len, { 0 }) }
extern "C" fn early_return(err: *mut c_char, err_len: usize) -> i32 { guarded!(-1, err, err_len, { if err.is_null() { return -2; } 5 }) }
extern "C" fn void_panic() { guarded!((), std::ptr::null_mut::<c_char>(), 0usize, { panic!("void") }) }

fn text(buf: &[c_char]) -> String { unsafe { CStr::from_ptr(buf.as_ptr()) }.to_string_lossy().into_owned() }

fn main() {
    let mut fails = 0;
    let mut check = |ok: bool, what: &str| { println!("{} {}", if ok { "ok  " } else { "FAIL" }, what); if !ok { fails += 1; } };

    let mut err = [0 as c_char; 256];
    check(forced_panic(err.as_mut_ptr(), err.len()) == -1, "a panic in an export returns the failure value");
    check(text(&err) == "translator panic: forced for the test", "the panic text reaches the error buffer");
    let mut err = [0 as c_char; 256];
    formatted_panic(err.as_mut_ptr(), err.len());
    check(text(&err) == "translator panic: formatted 7", "a formatted panic message is kept");
    // the control: a body that does not panic is returned untouched and writes no message
    let mut quiet = [0 as c_char; 16];
    check(no_panic(quiet.as_mut_ptr(), quiet.len()) == 0 && text(&quiet).is_empty(), "a body that does not panic is returned untouched");
    check(early_return(std::ptr::null_mut(), 0) == -2 && early_return(quiet.as_mut_ptr(), quiet.len()) == 5, "return inside the body still returns");
    // a short buffer is cut and ends in a zero byte; no buffer and a zero length are survived
    let mut tiny = [0x55 as c_char; 8];
    forced_panic(tiny.as_mut_ptr(), tiny.len());
    check(text(&tiny) == "transla", "a short buffer holds a cut message with its terminator");
    check(forced_panic(std::ptr::null_mut(), 0) == -1 && forced_panic(tiny.as_mut_ptr(), 0) == -1, "no error buffer is survived");
    void_panic();
    check(true, "a panic in a function without a result is survived");
    // the settings the next call would inherit are cleared by a panic, and kept by a call that did not panic
    RSC.with(|c| c.set(8));
    TG_LEN.with(|s| s.borrow_mut()[0] = 64);
    no_panic(quiet.as_mut_ptr(), quiet.len());
    check(RSC.with(|c| c.get()) == 8 && TG_LEN.with(|s| s.borrow()[0]) == 64, "a call that did not panic leaves the settings alone");
    forced_panic(err.as_mut_ptr(), err.len());
    check(RSC.with(|c| c.get()) == 0 && TG_LEN.with(|s| s.borrow()[0]) == 0, "a panic clears the settings");
    println!("{}", if fails == 0 { "guard_test: ok".to_string() } else { format!("guard_test: {fails} failures") });
    std::process::exit(if fails == 0 { 0 } else { 1 });
}
