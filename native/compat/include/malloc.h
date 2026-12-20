/* compat shim for <malloc.h> (macOS only has <malloc/malloc.h>). */
#pragma once
#include <stdlib.h>
#include <alloca.h>
#include <malloc/malloc.h>
#include "../ltcompat.h"
