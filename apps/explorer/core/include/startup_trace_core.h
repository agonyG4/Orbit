#ifndef ASTREA_EXPLORER_STARTUP_TRACE_CORE_H
#define ASTREA_EXPLORER_STARTUP_TRACE_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

void explorer_startup_trace_start(void);
bool explorer_startup_trace_enabled(void);
void explorer_startup_trace_emit(ExplorerCoreString milestone, ExplorerCoreString detail, bool first_only);
/* A negative elapsed time means this mark should not be emitted. */
double explorer_startup_trace_elapsed_ms(ExplorerCoreString milestone, bool first_only);

typedef struct FrameTrace FrameTrace;
FrameTrace *explorer_frame_trace_new(void);
void explorer_frame_trace_free(FrameTrace *trace);
/* A zero-length view means unchanged; other views borrow the trace. */
ExplorerCoreString explorer_frame_trace_observe(FrameTrace *trace, ExplorerCoreString path,
                                                int32_t rows, int32_t named,
                                                int32_t refined, bool loading);

#ifdef __cplusplus
}
#endif
#endif
