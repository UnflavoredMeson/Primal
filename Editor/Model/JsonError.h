// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include "Common/PrimitiveTypes.h"

namespace primal::editor::model
{

// Why a JSON file can't be read or written. Apart from JsonFile.h, which brings the whole JSON library along.
enum class JsonError : u8
{
    missing_file,
    cannot_read,
    bad_format, // not JSON
    cannot_write,
};

}
