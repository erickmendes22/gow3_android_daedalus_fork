// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_cpu_binding_memo.h"
#include <cassert>
int main() {
    Vulkan::Ub2CpuBindingMemo::State<unsigned> state;
    assert(state.Epoch() == 1);
    assert(state.Change(5));
    assert(!state.Change(5));
    assert(state.Change(6));
    assert(!state.Change(6));
    auto epoch = state.Epoch();
    state.Invalidate();
    assert(state.Epoch() != epoch && state.Change(6));
    assert(!state.Change(6));
    assert(state.Change(0) && state.Change(0));
    state.Invalidate();
    assert(state.Change(5));
}
