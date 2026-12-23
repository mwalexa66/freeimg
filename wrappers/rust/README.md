# freeimg Rust Wrapper

Zero-dependency safe Rust FFI wrapper for the standalone ANSI C89 `freeimg` library.

## Usage

```bash
# Default (links against msvc/bin/x64/Release/freeimg.lib on Windows MSVC, or lib/ on MinGW/Linux)
cargo run --example demo

# Static linking (zero runtime DLL needed!)
FREEIMG_STATIC=1 cargo run --example demo
```

On Windows PowerShell (static):

```powershell
$env:FREEIMG_STATIC = "1"
cargo run --example demo
```
