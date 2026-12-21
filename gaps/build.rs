fn main() {
    println!("cargo:rerun-if-changed=src/gtk_edges.c");
    let mut native = cc::Build::new();
    for package in ["gtk+-3.0", "gtk-layer-shell-0"] {
        let library = pkg_config::probe_library(package)
            .unwrap_or_else(|err| panic!("Cannot find {package}: {err}"));
        native.includes(library.include_paths);
    }
    native.file("src/gtk_edges.c").compile("gtk_edges");
}
