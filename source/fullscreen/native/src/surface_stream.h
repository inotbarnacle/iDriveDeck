#ifndef ID6_SURFACE_STREAM_H
#define ID6_SURFACE_STREAM_H

#include "surface_protocol.h"
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>

enum surface_read { surface_read_error = -2, surface_read_closed = -1,
                    surface_read_idle, surface_read_state };

struct surface_stream {
    struct surface_state partial;
    size_t used;
};

/* Read pending frames without rendering intermediate telemetry samples. Keep an
 * incomplete record across reads and cap the amount drained before each post. */
static inline enum surface_read surface_read_latest(int fd, struct surface_stream *stream,
                                                    struct surface_state *latest, bool *changed_page)
{
    struct surface_state batch[16];
    unsigned char *bytes = (unsigned char *)batch;
    enum surface_read status = surface_read_idle;
    *changed_page = false;
    for (unsigned pass = 0; pass < 8; ++pass) {
        if (stream->used) memcpy(bytes, &stream->partial, stream->used);
        const ssize_t n = read(fd, bytes + stream->used, sizeof batch - stream->used);
        if (!n) return stream->used ? surface_read_error : surface_read_closed;
        if (n < 0) {
            if (errno == EINTR) continue;
            return errno == EAGAIN || errno == EWOULDBLOCK ? status : surface_read_error;
        }
        const size_t total = stream->used + (size_t)n;
        const size_t count = total / sizeof *batch;
        for (size_t i = 0; i < count; ++i) {
            if (batch[i].magic != surface_magic) return surface_read_error;
            if (batch[i].page != latest->page) *changed_page = true;
            *latest = batch[i];
            status = surface_read_state;
        }
        stream->used = total % sizeof *batch;
        if (stream->used) memcpy(&stream->partial, bytes + count * sizeof *batch, stream->used);
    }
    return status;
}

#endif
