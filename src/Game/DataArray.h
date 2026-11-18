#pragma once

#include <rex/types.h>
#include "DataNode.h"
#include "Symbol.h"

namespace band3 {

struct DataArray {
    // nodes in array
    rex::BE<uint32_t> mNodes;

    // the file this array belongs to
    rex::BE<uint32_t> mFile;

    // number of nodes in this array
    rex::BE<short> mSize;

    // number of references
    rex::BE<short> mRefs;

    // the line of the file this array is in
    rex::BE<short> mLine;

    // unused in retail build
    rex::BE<short> mDeprecated;
};

}
