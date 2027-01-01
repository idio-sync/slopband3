// Included before each generated source (cmake/direct_calls.cmake), after the
// list of the functions it names that something may replace: a hook in src, or
// the SDK's DLLs, which have some of them. Those have
//   #define BAND3_WEAK_<function> ~, WEAK
// and stay as the generated code has them, called by their weak name. Any other
// is called as __imp__<function>, which is the function itself.
#pragma once

#undef DECLARE_REX_FUNC
#undef DEFINE_REX_FUNC

#define BAND3_DC_SECOND(a, b, ...) b
#define BAND3_DC_PICK(...) BAND3_DC_SECOND(__VA_ARGS__)
#define BAND3_DC_CAT2(a, b) a##b
#define BAND3_DC_CAT(a, b) BAND3_DC_CAT2(a, b)
// WEAK or DIRECT; the names are pasted here, as a function may be named as a macro
#define BAND3_DC_KIND(name) BAND3_DC_PICK(BAND3_WEAK_##name, DIRECT, )

#define DECLARE_REX_FUNC(name) \
	BAND3_DC_CAT(BAND3_DC_DECLARE_, BAND3_DC_KIND(name))(name, __imp__##name, "__imp__" #name)
#define BAND3_DC_DECLARE_WEAK(name, self, self_text) \
	REX_EXTERN(name);                                \
	REX_EXTERN(self)
#define BAND3_DC_DECLARE_DIRECT(name, self, self_text) \
	REX_EXTERN(name) __asm__(self_text);               \
	REX_EXTERN(self)

// the weak name is there for a direct function too: band3's own code and the
// function table use it, and the check after linking looks at it
#define DEFINE_REX_FUNC(name)                            \
	BAND3_DC_CAT(BAND3_DC_DEFINE_, BAND3_DC_KIND(name))  \
	(name, band3_dc_weak_##name, __imp__##name, #name, "__imp__" #name)
#define BAND3_DC_DEFINE_WEAK(name, weak_name, self, text, self_text)                     \
	__attribute__((alias(self_text))) __attribute__((weak, noinline)) extern "C" REX_FUNC(name); \
	REX_RECOMPILED_CODE_SECTION REX_EXTERN(self)
#define BAND3_DC_DEFINE_DIRECT(name, weak_name, self, text, self_text)                   \
	__attribute__((alias(self_text))) __attribute__((weak)) extern "C" REX_FUNC(weak_name) __asm__(text); \
	REX_RECOMPILED_CODE_SECTION REX_EXTERN(self)
