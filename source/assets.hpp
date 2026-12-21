/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2026 Twilight 3D Finland Oy. All rights reserved.
*/
#pragma once

#include <mango/filesystem/path.hpp>

namespace ifap::assets
{
    // Resolve asset root once at startup. ifap.hbs beside the binary wins;
    // otherwise load from ../data/ next to the executable.
    void initialize();

    const mango::filesystem::Path& data();
}
