// band3's access to the guest kernel and memory on rexglue v0.11, in place of
// v0.10's rex/system/kernel_state.h, xmemory.h and the X* object headers.
//
// v0.10                                   v0.11 (here)
// REX_KERNEL_STATE(), kernel_state()      band3::sdk::Runtime() (rex::kernel::TitleRuntime*)
// kernel_memory()->SystemHeapAlloc/Free   band3::sdk::SystemHeap()->SystemHeapAlloc/Free
// kernel_memory()->virtual_membase()      band3::sdk::Membase()
// kernel_memory()->LookupHeap etc.        band3::sdk::AddressSpace() (guest threads only)
// checked reads/writes                    band3::sdk::Memory() (GuestMemory*)
// ->content_manager()                     Runtime()->GetContentManager()
// REX_KERNEL_OBJECTS()                    &Runtime()->GetObjectTable()
// ->TerminateTitle()                      Runtime()->GetTitleExit().TerminateTitle()
// CompleteOverlapped{Immediate,Deferred}Ex  band3::sdk::Overlapped() (IOverlappedDispatcher*)
// rex::runtime::ResolveIndirectFunction   rex::ppc::ResolveFunction
// rex::memory::GuestPtr                   unchanged (rex/memory/mapped_ptr.h)

#pragma once

#include <rex/kernel/guest_memory.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/thread_state.h>
#include <rex/kernel/title_exit.h>
#include <rex/kernel/title_runtime.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/module.h>
#include <rex/ppc/recompiled_code.h>

namespace band3::sdk {

// the loaded title's runtime, null before it loads and once shutdown starts
inline rex::kernel::TitleRuntime* Runtime() {
  return rex::kernel::GetProcessRuntime();
}

// The running context a mid-function hook's register belongs to. The generated
// code passes the hook its context's own registers by reference (ctx.r13), so
// the hook can reach r1 and the rest, which v0.11 doesn't pass a hook (and the
// thread's bound context may be another one, inside a call band3 made).
inline PPCContext& ContextOf(PPCRegister& r13) {
  return *reinterpret_cast<PPCContext*>(reinterpret_cast<uint8_t*>(&r13) - offsetof(PPCContext, r13));
}

// the title's system heap (SystemHeapAlloc, SystemHeapFree), null without a title
inline rex::kernel::ISystemHeap* SystemHeap() {
  rex::kernel::TitleRuntime* runtime = Runtime();
  return runtime ? &runtime->GetGuestHeap() : nullptr;
}

// the host address of guest address 0, null without a title
inline uint8_t* Membase() {
  rex::kernel::TitleRuntime* runtime = Runtime();
  return runtime ? runtime->GetMembase().GetBase() : nullptr;
}

// checked guest memory (reads, writes, allocations that report unmapped ranges), null without a title
inline rex::kernel::GuestMemory* Memory() {
  return REX_GUEST_MEMORY();
}

// The guest address space with its heaps (LookupHeap, the heap list). v0.11
// keeps it private except through a guest thread's state, so this is null off
// a guest thread.
inline rex::kernel::GuestAddressSpace* AddressSpace() {
  rex::kernel::ThreadState* thread = rex::kernel::ThreadState::Get();
  return thread ? thread->GetAddressSpace() : nullptr;
}

// the title's object table, null without a title
inline rex::kernel::IObjectTable* Objects() {
  rex::kernel::TitleRuntime* runtime = Runtime();
  return runtime ? &runtime->GetObjectTable() : nullptr;
}

// sets the guest event a handle names; false when it names none
inline bool SetGuestEvent(uint32_t handle) {
  rex::kernel::IObjectTable* objects = Objects();
  if (!handle || !objects) return false;
  rex::kernel::Pinned<rex::kernel::IGuestEvent> event(objects->Get(handle));
  if (!event) return false;
  event->Set();
  return true;
}

// The host socket behind a guest socket handle, or ~0. rexglue v0.11 keeps its
// sockets inside rexxam with no public way to them.
// TODO(rexglue 0.11 port, content/online milestone): find the host socket
// again (a socket hook of band3's own, or an SDK API); until then online play's
// native-socket paths (Liveless receives, the Rooms NAT punch) see no socket.
inline uint64_t NativeSocket(uint32_t /*guest_handle*/) {
  return ~uint64_t{0};
}

// the dispatcher that completes guest overlapped operations, null when nothing serves it
inline rex::kernel::IOverlappedDispatcher* Overlapped() {
  return REX_INTERFACE(rex::kernel::IOverlappedDispatcher);
}

}  // namespace band3::sdk
