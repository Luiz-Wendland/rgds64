#ifndef RGDS_VERTEX_STREAM_H
#define RGDS_VERTEX_STREAM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
/* CPU-side offset planner. GL consumes the same interleaved bytes and draw
 * order as the donor. Alignment is to the current shader vertex stride,
 * not merely four bytes; glDrawArrays(first) then needs no attrib rebind. */
enum { RGDS_STREAM_BYTES=1024*1024 };
typedef struct { size_t end; bool allocated; } RgdsVertexStream;
typedef struct { size_t offset; int first; bool orphan; } RgdsStreamRange;
static inline void rgds_vertex_stream_begin(RgdsVertexStream *s){
    *s=(RgdsVertexStream){0};
}
static inline bool rgds_vertex_stream_plan(RgdsVertexStream *s,size_t bytes,
    size_t stride,RgdsStreamRange *range){
    if(!stride||!bytes||bytes%stride||bytes>RGDS_STREAM_BYTES||stride>RGDS_STREAM_BYTES)
        return false;
    size_t offset=s->end,rem=offset%stride;
    if(rem)offset+=stride-rem;
    const bool orphan=!s->allocated||offset>RGDS_STREAM_BYTES-bytes;
    if(orphan)offset=0;
    *range=(RgdsStreamRange){offset,(int)(offset/stride),orphan};
    s->allocated=true;s->end=offset+bytes;
    return true;
}
#endif
