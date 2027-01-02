// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

// What an import can be told, and how it can fail. Apart from AssetImport.h, whose geometry headers the code that only
// keeps the settings doesn't need.
namespace primal::tools
{

// The log has the details.
enum class AssetImportError : u32
{
    missing_source,
    bad_source, // it can't be read as what it should be
    no_meshes,
    different_sizes, // of the images that make one texture
    different_formats,
    needs_six_images, // a cube has as many, or one that is twice as wide as high
    too_large,
    no_gpu,     // the maps of an environment are made with one
    processing, // the source is fine, making the asset from it failed
};

enum class TextureShape : u32
{
    flat, // with several images: an array
    volume,
    cube, // from six faces, or from pictures of the whole surroundings
};

enum class TextureFormat : u32
{
    automatic,
    bc1,
    bc3,
    bc4,
    bc5,
    bc6h,
    bc7,
    rgba8,
    rgba16f,
    rgba32f,
};

enum class ColorSpace : u32
{
    automatic,
    srgb,
    linear,
};

enum class IblMap : u32
{
    diffuse,
    specular,
};

}
