# The long wait where scrolling turns back (31 December 2026)

A saved news page, 17,594 points longer than the window, scrolled down with the wheel and up again on a PowerBook6,2 (kernel 7.3.9-r25): in 9
of 12 runs of a minute the longest wait for a picture, 279 to 560 ms where 110 is usual, came at the very bottom or just above it, as the
wheel turned back up. With r448 and r449 alike, so no new fault. It isn't the picture of the screen that the test takes: that came 5 s later.

What happens there isn't known yet. First to look at: whether the page's own scripts answer the change of direction, as news sites do with a
bar at the top that comes back; then which process is at work in that moment (the page's, the window's, X), and whether more than the strip
that scrolled in is drawn anew.
