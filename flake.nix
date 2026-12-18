{
  description = "phenex HIP-resident Qwen3-TTS server";

  inputs.nixpkgs.url = "github:nixos/nixpkgs/39b5f66b5e5b20ccd09f8bb68dfb44126068fe94";

  outputs =
    { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = import nixpkgs { inherit system; };
      phenex = pkgs.stdenv.mkDerivation {
        pname = "phenex";
        version = "0.1.0";
        src = ./.;
        nativeBuildInputs = [
          pkgs.cmake
          pkgs.ninja
        ];
        buildInputs = with pkgs.rocmPackages; [
          clr
          hipblas
          rocblas
        ];
        cmakeFlags = [
          "-DCMAKE_BUILD_TYPE=Release"
          "-DBUILD_SHARED_LIBS=OFF"
          "-DGGML_HIP=ON"
          "-DGGML_HIP_GRAPHS=OFF"
          "-DGGML_CUDA_GRAPHS=OFF"
          "-DGGML_CCACHE=OFF"
          "-DGGML_NATIVE=OFF"
          "-DAMDGPU_TARGETS=gfx1031"
          "-DCMAKE_HIP_ARCHITECTURES=gfx1031"
          "-DCMAKE_HIP_COMPILER=${pkgs.rocmPackages.clr.hipClangPath}/clang++"
        ];
        installPhase = ''
          runHook preInstall
          install -Dm755 phenex "$out/bin/phenex"
          runHook postInstall
        '';
        meta = {
          description = "Qwen3-TTS speech synthesis server for HIP";
          homepage = "https://github.com/labi-le/phenex";
          mainProgram = "phenex";
        };
      };
    in
    {
      packages.${system} = {
        default = phenex;
        phenex = phenex;
      };
    };
}
