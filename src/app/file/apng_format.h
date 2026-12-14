// Copyright (C) 2026 Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

#pragma once

namespace app
{

class FileFormat;
class FileOp;

// Creates the whole document from a PNG/APNG file.
bool load_apng_document(FileOp* fop);

// Reports the problems found by load_apng_document().
void show_apng_load_warnings(FileOp* fop);

// Asks how to save an animation with the ".png" extension. Returns "png" for
// a numbered sequence, the APNG format, or nullptr if the user cancelled.
FileFormat* choose_png_save_format(FileOp* fop, FileFormat* png);

} // namespace app
