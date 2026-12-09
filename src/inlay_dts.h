#pragma once
#include <cstdint>

namespace inlay_dts {
enum Kind { Action, AsyncAction, Slot, Document, Buffer, Model, Portal, Terminal };
using Name = void (*)(void*, const char*);
using Visit = void (*)(const void*, Kind, Name, void*);
uint32_t write(Visit bindings, const void* owner, char* output, uint32_t capacity) noexcept;
}
