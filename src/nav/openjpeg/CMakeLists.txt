# FlightMap's C++17 decoder for the lossless GRIB2 template 5.40 profile.
add_library(flightmap_openjpeg STATIC
    J2kDecoder.cpp J2kDecoder.h
    CodeBlock.cpp CodeBlock.h
)
target_compile_features(flightmap_openjpeg PUBLIC cxx_std_17)
if(MSVC)
    target_compile_options(flightmap_openjpeg PRIVATE /utf-8)
endif()
