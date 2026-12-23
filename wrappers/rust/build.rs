use std::env;
use std::path::PathBuf;

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .parent()
        .and_then(|p| p.parent())
        .expect("wrappers/rust must reside under <repo>/wrappers/rust");

    let target_os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    let target_env = env::var("CARGO_CFG_TARGET_ENV").unwrap_or_default();
    let target_arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap_or_default();

    println!("cargo:rerun-if-env-changed=FREEIMG_LIB_DIR");
    println!("cargo:rerun-if-env-changed=FREEIMG_STATIC");

    let lib_dir = if let Ok(custom) = env::var("FREEIMG_LIB_DIR") {
        PathBuf::from(custom)
    } else if target_os == "windows" && target_env == "msvc" {
        let plat = if target_arch == "x86" { "Win32" } else { "x64" };
        repo_root.join("msvc").join("bin").join(plat).join("Release")
    } else {
        repo_root.join("lib")
    };

    println!("cargo:rustc-link-search=native={}", lib_dir.display());

    let use_static = env::var("FREEIMG_STATIC").map(|v| v == "1").unwrap_or(false);
    if use_static {
        if target_os == "windows" && target_env == "msvc" {
            /* Pass MSVC static archive directly to link.exe (supports /GL LTCG objects) */
            println!("cargo:rustc-link-lib=static:-bundle=freeimg_static");
            println!("cargo:rustc-link-arg=/LTCG");
        } else {
            println!("cargo:rustc-link-lib=static=freeimg_static");
            if target_os != "windows" {
                println!("cargo:rustc-link-lib=dylib=m");
                println!("cargo:rustc-link-lib=dylib=pthread");
            }
        }
    } else {
        println!("cargo:rustc-link-lib=dylib=freeimg");
    }
}
