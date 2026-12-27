fn main() {
    cxx_build::bridges(["src/lib.rs", "src/power.rs", "src/ime.rs"])
        .std("c++20")
        .compile("desktop-kwin-bridge");
    println!("cargo:rerun-if-changed=src/lib.rs");
    println!("cargo:rerun-if-changed=src/power.rs");
    println!("cargo:rerun-if-changed=src/ime.rs");
}
