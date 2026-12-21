fn main() {
    let sources = [
        "src/notification/mod.rs",
        "src/window/mod.rs",
        "src/settings.rs",
    ];
    cxx_build::bridges(sources)
        .std("c++20")
        .compile("desktop-plasma-bridge");
    for source in sources {
        println!("cargo:rerun-if-changed={source}");
    }
}
