{
  description = "gesso: a rendering engine with zero dependencies";
  # r++, the C++ compiler. To use a local checkout instead, uncommitted edits
  # included: `nix develop --override-input revise git+file:///mnt/projects/revise`.
  # `nix flake update revise` moves to its newest version.
  inputs.revise = {
    url = "github:jordanschupbach/revise";
    inputs.systems.follows = "systems";
    inputs.flake-utils.follows = "flake-utils";
  };
  # The nixpkgs that revise is tested with, so that r++ and g++ here share one
  # libstdc++.
  inputs.nixpkgs.follows = "revise/nixpkgs";
  inputs.systems.url = "github:nix-systems/default";
  inputs.flake-utils = {
    url = "github:numtide/flake-utils";
    inputs.systems.follows = "systems";
  };

  outputs =
    {
      nixpkgs,
      flake-utils,
      revise,
      ...
    }:
    flake-utils.lib.eachDefaultSystem (
      system:
      let
        pkgs = nixpkgs.legacyPackages.${system};
        # Some versions of r++ read memory after freeing it, and then refuse correct code. This
        # changes nothing in versions where that is fixed, and can go once flake.lock has one.
        rxx = revise.packages.${system}.rxx.overrideAttrs (old: {
          postPatch = (old.postPatch or "") + ''
            sed -i -e '/^        s = ps ? \*ps : NULL;$/d' \
              -e 's/^        if (ps && (\*ps)->d) return (\*ps)->d->ty;$/        s = ps ? *ps : NULL;\n        if (s \&\& s->d) return s->d->ty;/' rxx/tmpl.c
          '';
        });
        # Display servers and input for `make test-window`.
        windowTools = pkgs.lib.optionals pkgs.stdenv.hostPlatform.isLinux [
          pkgs.xvfb
          pkgs.weston
          pkgs.sway-unwrapped # which has input methods
          pkgs.fcitx5 # an input method for X11
          pkgs.xprop
          pkgs.xwayland # for `make test-shared`
          pkgs.xdotool
          pkgs.jwm # a window manager, which closes windows
          pkgs.setxkbmap
          pkgs.xclip
          pkgs.wl-clipboard
        ];
        # For `make test-gpu`, and the libraries that find the drivers.
        gpu = pkgs.lib.optionalAttrs pkgs.stdenv.hostPlatform.isLinux {
          LD_LIBRARY_PATH = pkgs.lib.makeLibraryPath [ pkgs.vulkan-loader pkgs.libglvnd ];
          VK_ADD_LAYER_PATH = "${pkgs.vulkan-validation-layers}/share/vulkan/explicit_layer.d";
          GESSO_GPU_HEADERS = "${pkgs.symlinkJoin { name = "gpu-headers"; paths = [ pkgs.vulkan-headers pkgs.libglvnd.dev ]; }}/include";
          GESSO_VULKAN_SOFTWARE = "${pkgs.mesa}/share/vulkan/icd.d/lvp_icd.${pkgs.stdenv.hostPlatform.parsed.cpu.name}.json";
          GESSO_OPENGL_SOFTWARE = "${pkgs.mesa}/share/glvnd/egl_vendor.d/50_mesa.json";
        };
        # For `make test-fonts`: what gesso is compared with, and fonts of every kind that it
        # reads. Examples and tests that need some font take GESSO_FONT, the same everywhere.
        fontTools = [ pkgs.pkg-config pkgs.freetype (pkgs.harfbuzz.override { withRaster = true; }) pkgs.libpng pkgs.libjpeg_turbo ];
        fonts = {
          GESSO_FONT = "${pkgs.dejavu_fonts}/share/fonts/truetype/DejaVuSans.ttf;${pkgs.lohit-fonts.devanagari}/share/fonts/truetype/Lohit-Devanagari.ttf;${pkgs.noto-fonts-color-emoji}/share/fonts/noto/NotoColorEmoji.ttf${pkgs.lib.concatMapStrings (name: ";${pkgs.noto-fonts}/share/fonts/noto/${name}.ttf") [ "NotoSansThai" "NotoSansKhmer" "NotoSansMyanmar" "NotoSansSinhala" "NotoSerifTibetan" ]}";
          # The variable one of an example.
          GESSO_VARIABLE_FONT = "${pkgs.inter}/share/fonts/truetype/InterVariable.ttf";
          # Emoji and others in color, in each way that fonts have for them; for `make test-color`.
          GESSO_TEST_COLOR = "${pkgs.runCommand "test-color" { } "mkdir $out; tar -xf ${pkgs.harfbuzz.src} -C $out --strip-components=4 --wildcards '*/test/api/fonts/'{'NotoColorEmoji*','TwemojiMozilla*','sbix.ttf','chromacheck*','COLRv0*','noto_handwriting*','test_glyphs*'}; cp ${pkgs.noto-fonts-color-emoji.src}/fonts/{Noto-COLRv1,NotoColorEmoji}.ttf $out"}";
          # The files that libpng is tested with, also damaged ones; for `make test-png`.
          GESSO_TEST_PNG = "${pkgs.runCommand "test-png" { } "mkdir $out; tar -xf ${pkgs.libpng.src} -C $out --strip-components=2 --wildcards '*/contrib/*.png'"}";
          GESSO_TEST_JPEG = "${pkgs.runCommand "test-jpeg" { } "mkdir $out; cp $(find ${pkgs.libjpeg_turbo.src} -name '*.jpg') $out"}";
          GESSO_TEST_FONTS = "${pkgs.dejavu_fonts} ${pkgs.liberation_ttf} ${pkgs.gyre-fonts} ${pkgs.noto-fonts-cjk-sans} ${pkgs.amiri} ${pkgs.scheherazade-new} ${pkgs.noto-fonts-color-emoji} ${toString (map (script: pkgs.lohit-fonts.${script}) [ "bengali" "devanagari" "gujarati" "gurmukhi" "kannada" "malayalam" "odia" "tamil" "telugu" ])}";
          # Variable fonts: large ones, and the small ones that HarfBuzz is tested with.
          GESSO_TEST_VARIABLE = "${pkgs.runCommand "test-variable" { } "mkdir $out; tar -xf ${pkgs.harfbuzz.src} -C $out --strip-components=4 --wildcards '*/test/api/fonts/'{'AdobeVF*','Estedad*','Mada-VF*','Roboto-Variable*','SourceS*Variable*','TestAvar2Instance.ttf','TestCFF2VF*','TestGVAR*'}; cp ${pkgs.inter}/share/fonts/truetype/InterVariable*.ttf ${pkgs.recursive}/share/fonts/truetype/Recursive_VF*.ttf ${pkgs.source-serif}/share/fonts/variable/*.otf ${pkgs.noto-fonts-cjk-sans}/share/fonts/opentype/noto-cjk/*.ttc $out; cp ${pkgs.roboto-flex}/share/fonts/truetype/*.ttf $out/RobotoFlex.ttf"}";
          # For `make test-bidi` and `make characters`.
          GESSO_UNICODE = "${pkgs.unicode-character-database}/share/unicode";
          # What the universal shaping engine adds to them, for `make characters`.
          GESSO_UNIVERSAL = "${pkgs.runCommand "universal" { } "mkdir $out; tar -xf ${pkgs.harfbuzz.src} -C $out --strip-components=3 --wildcards '*/src/ms-use/*'"}";
          # Fonts for the scripts of South and Southeast Asia, and Noto for nearly all others.
          GESSO_TEST_SCRIPTS = "${pkgs.noto-fonts} ${pkgs.tlwg} ${pkgs.khmeros} ${pkgs.lklug-sinhala}";
        };
        # For `make test-keys` and `make symbols`: what gesso is compared with, and all layouts.
        keyTools = pkgs.lib.optionals pkgs.stdenv.hostPlatform.isLinux [ pkgs.libxkbcommon ];
        keys = pkgs.lib.optionalAttrs pkgs.stdenv.hostPlatform.isLinux {
          GESSO_KEY_LAYOUTS = "${pkgs.xkeyboard_config}/share/X11/xkb";
          GESSO_KEY_SYMBOLS = "${pkgs.xorgproto}/include/X11/keysymdef.h";
          GESSO_KEY_COMPOSE = "${pkgs.libx11}/share/X11/locale/en_US.UTF-8/Compose";
        };
        # For `make test-windows`: Wine, and mingw-w64 with the headers and libraries of Windows.
        mingw = pkgs.pkgsCross.mingw-msvcrt-x86_64;
        threads = mingw.windows.mcfgthreads;
        onX64Linux = pkgs.lib.optionalAttrs (system == "x86_64-linux");
        windowsTools = pkgs.lib.optionals (system == "x86_64-linux") [ pkgs.wine64 mingw.buildPackages.gcc ];
        windows = onX64Linux (
          let
            inherit (mingw.stdenv) cc;
            target = mingw.stdenv.hostPlatform.config;
            cxx = "${cc.cc}/include/c++/${cc.cc.version}";
          in
          {
            RCC_X64_WINDOWS_CXX_INCLUDE_PATH = "${cxx}:${cxx}/${target}:${cxx}/backward";
            RCC_X64_WINDOWS_INCLUDE_PATH = "${pkgs.lib.getDev cc.libc}/include:${pkgs.lib.getDev threads}/include";
            RCC_X64_WINDOWS_LIBRARY_PATH = "${pkgs.lib.getLib cc.libc}/lib:${threads}/lib:${cc.cc}/lib/gcc/${target}/${cc.cc.version}:${cc.cc}/${target}/lib";
            NIX_CFLAGS_COMPILE_x86_64_w64_mingw32 = "-isystem ${pkgs.lib.getDev threads}/include";
            NIX_LDFLAGS_x86_64_w64_mingw32 = "-L${threads}/lib";
          }
        );
      in
      {
        devShells.default = pkgs.mkShell (fonts // keys // gpu // windows // {
          packages = [
            rxx
            pkgs.gnumake
            pkgs.glslang # the rest is for `make shaders`
            pkgs.spirv-cross
            pkgs.directx-shader-compiler
          ]
          ++ fontTools ++ keyTools ++ windowTools ++ windowsTools;
          hardeningDisable = [ "all" ]; # as r++, for fair comparisons with g++
        });
        checks.default = pkgs.stdenv.mkDerivation (fonts // keys // gpu // windows // {
          name = "gesso-tests";
          FONTCONFIG_FILE = pkgs.makeFontsConf { fontDirectories = [ ]; }; # Wine complains without one
          src = ./.;
          nativeBuildInputs = [ rxx pkgs.glslang pkgs.spirv-cross pkgs.directx-shader-compiler ] ++ fontTools ++ keyTools ++ windowTools ++ windowsTools;
          hardeningDisable = [ "all" ];
          buildPhase = "make -j$NIX_BUILD_CORES test test-gcc test-fonts test-png test-jpeg${pkgs.lib.optionalString pkgs.stdenv.hostPlatform.isLinux " test-window test-keys test-gpu"}${pkgs.lib.optionalString (system == "x86_64-linux") " test-windows"}";
          installPhase = "touch $out";
        });
      }
    );
}
