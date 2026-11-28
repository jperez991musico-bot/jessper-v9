cmake_minimum_required(VERSION 3.22)
project(stageloop_native)
set(CMAKE_CXX_STANDARD 17)

find_package(oboe REQUIRED CONFIG)      # build.gradle: implementation("com.google.oboe:oboe:1.9.0") + buildFeatures { prefab = true }

add_library(stageloop_native SHARED
    native_audio.cpp
    library_jni.cpp
    ../engine/AudioEngine.cpp
    ../library/AudioDecode.cpp
    ../library/Json.cpp
    ../library/KontaktReader.cpp
    ../library/Library.cpp
    ../library/MiniXml.cpp
    ../library/Sf2Index.cpp)
target_include_directories(stageloop_native PRIVATE ../engine ../library)

# Lector de Kontakt 4.2–8 portado de ConvertWithMoss (LGPL-3.0): biblioteca compartida APARTE,
# enlazada dinámicamente, para cumplir la LGPL (se puede reemplazar sin recompilar Jessper).
add_library(jessper_kontakt SHARED ../library/KontaktNi.cpp)
target_include_directories(jessper_kontakt PRIVATE ../library)
target_compile_options(stageloop_native PRIVATE -O3 -ffast-math)
target_link_libraries(stageloop_native oboe::oboe log z jessper_kontakt)   # z = zlib del NDK (XML de Kontakt 1–4.2.1)
