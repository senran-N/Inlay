#pragma once
#include "quickjs.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Private C seam next to the pinned QuickJS serializer. Nothing from the live
   runtime is ever installed in the candidate; it receives a single decoded graph. */
JSValue inlay_qjs_snapshot_hooks(JSContext* live, JSContext* staged, JSValueConst hooks, size_t byte_limit);
#ifdef __cplusplus
}
#endif
