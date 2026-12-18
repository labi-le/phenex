{ pkgs ? import <nixpkgs> { } }:

pkgs.mkShell {
  packages = with pkgs; [
    cmake
    ninja
    gcc
    clang-tools
    gnumake
    pkg-config
    git
  ];

  shellHook = ''
    echo "phenex dev shell ready."
    echo "Set ROCM_PATH to the ROCm toolchain prefix before building release-hip."
  '';
}
