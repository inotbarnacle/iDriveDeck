#include "surface_stream.h"
#include <assert.h>
#include <fcntl.h>

int main(void)
{
    struct surface_stream stream = {0};
    struct surface_state latest = {0};
    struct surface_state sent = {0};
    bool changed_page;
    int fd[2];
    assert(pipe(fd) == 0);
    assert(fcntl(fd[0], F_SETFL, O_NONBLOCK) == 0);

    sent.magic = surface_magic;
    sent.page = latest.page = surface_boost;
    sent.selection = 71;
    assert(write(fd[1], &sent, sizeof sent) == sizeof sent);
    sent.page = surface_hidden;
    assert(write(fd[1], &sent, sizeof sent) == sizeof sent);
    sent.page = surface_boost;
    sent.selection = 73;
    assert(write(fd[1], &sent, sizeof sent) == sizeof sent);
    assert(surface_read_latest(fd[0], &stream, &latest, &changed_page) == surface_read_state);
    assert(changed_page && latest.page == surface_boost && latest.selection == 73);
    assert(surface_read_latest(fd[0], &stream, &latest, &changed_page) == surface_read_idle);

    sent.selection = 74;
    const unsigned char *bytes = (const unsigned char *)&sent;
    assert(write(fd[1], bytes, 117) == 117);
    assert(surface_read_latest(fd[0], &stream, &latest, &changed_page) == surface_read_idle);
    assert(stream.used == 117 && latest.selection == 73);
    assert(write(fd[1], bytes + 117, sizeof sent - 117) == sizeof sent - 117);
    assert(surface_read_latest(fd[0], &stream, &latest, &changed_page) == surface_read_state);
    assert(!changed_page && !stream.used && latest.selection == 74);

    sent.magic = 0;
    assert(write(fd[1], &sent, sizeof sent) == sizeof sent);
    assert(surface_read_latest(fd[0], &stream, &latest, &changed_page) == surface_read_error);
    assert(close(fd[1]) == 0);
    assert(surface_read_latest(fd[0], &stream, &latest, &changed_page) == surface_read_closed);
    assert(close(fd[0]) == 0);
    return 0;
}
