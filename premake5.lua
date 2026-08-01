workspace "ImageConverter"
    architecture "x64"
    configurations { "Release" }
    location ".build"
    startproject "ImageConverter"

project "ImageConverter"
    kind "ConsoleApp"
    language "C++"
    cppdialect "C++20"
    staticruntime "On"
    characterset "Unicode"
    systemversion "latest"
    warnings "Extra"
    targetdir "dist"
    objdir ".build/obj/%{prj.name}/%{cfg.buildcfg}"

    files {
        "src/**.h",
        "src/main.cpp",
        "src/dds_codec.cpp",
        "src/image_io_wic.cpp",
        "src/tga_codec.cpp",
        "src/webp_codec.cpp",
        "src/avif_codec.cpp",
        "src/iwi_codec.cpp",
        "src/app.rc",
        "src/app.manifest"
    }

    includedirs {
        "src",
        ".deps/prebuilt/include"
    }

    libdirs {
        ".deps/prebuilt/lib/x64/Release"
    }

    defines {
        "UNICODE",
        "_UNICODE",
        "WIN32_LEAN_AND_MEAN",
        "NOMINMAX"
    }

    links {
        "ole32",
        "windowscodecs",
        "webp"
    }

    if os.isfile(".deps/prebuilt/lib/x64/Release/sharpyuv.lib") then
        links { "sharpyuv" }
    end

    flags { "MultiProcessorCompile" }

    filter "system:windows"
        systemversion "latest"

    filter "configurations:Release"
        runtime "Release"
        symbols "Off"
        optimize "Speed"
        defines { "NDEBUG" }

    filter "action:vs*"
        buildoptions { "/permissive-", "/utf-8" }
