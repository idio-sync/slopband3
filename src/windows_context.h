#pragma once

// A Windows CONTEXT's program counter and stack pointer, and what else walking
// a stack by its functions' unwind data needs, for x86-64 and 64-bit ARM.
// Include <windows.h> first.

#ifdef _WIN32

namespace band3::windows_context {

#if defined(_M_ARM64)

inline DWORD64& Pc(CONTEXT& c) { return c.Pc; }
inline DWORD64& Sp(CONTEXT& c) { return c.Sp; }

// Steps out of a function without unwind data, a leaf: its return address is in
// the link register, and the stack is its caller's. A leaf can't have called
// another, so a second one in a row ends the walk (a zero program counter).
inline void StepOutOfLeaf(CONTEXT& c) { c.Pc = c.Pc == c.Lr ? 0 : c.Lr; }
// whether StepOutOfLeaf reads the stack
inline constexpr bool kLeafReadsStack = false;

// a function's length in bytes: in its entry when the unwind data is packed
// there, else in the first 18 bits of its .xdata record, in instructions
inline DWORD FunctionLength(const RUNTIME_FUNCTION& fn, DWORD64 image_base) {
    if (fn.Flag) return fn.FunctionLength * 4;
    return (*reinterpret_cast<const DWORD*>(image_base + fn.UnwindData) & 0x3FFFF) * 4;
}

#else

inline DWORD64& Pc(CONTEXT& c) { return c.Rip; }
inline DWORD64& Sp(CONTEXT& c) { return c.Rsp; }

// Steps out of a function without unwind data, a leaf: its return address is on
// top of the stack.
inline void StepOutOfLeaf(CONTEXT& c) {
    c.Rip = *reinterpret_cast<const DWORD64*>(c.Rsp);
    c.Rsp += 8;
}
// whether StepOutOfLeaf reads the stack
inline constexpr bool kLeafReadsStack = true;

// a function's length in bytes
inline DWORD FunctionLength(const RUNTIME_FUNCTION& fn, DWORD64) {
    return fn.EndAddress - fn.BeginAddress;
}

#endif

}  // namespace band3::windows_context

#endif
