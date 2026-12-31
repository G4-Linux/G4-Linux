# A page's process that the window ends itself (31 December 2026)

WebKit's window ends a page's process with signal 9 when it gets a message from it that a page may not send. The Browser hears "crashed", the
kernel says nothing, and the page has no last word. Patch 0301 mends the case that was found: a frame from another site that has looked at
navigator.locks, on a page whose process runs a worker too. What's left for update 25:

## Two rarer cases of the same check

`WebProcessProxy::hasCommittedClientOrigin()` knows two lists: what the process has loaded, and (with a worker in it) the process's own site.
WebKit found two more kinds of page that are in neither. Read in the source, not tried here.

1. **A frame inside a window or frame that's about:blank** (WebKit bug 315738, 1632df729cae = 314987@main, in 2.54). An empty document has its
   site from the one that made it. The page's process says so; the window works it out from the address and gets none. 2.54 keeps the document's
   own origin in WebFrameProxy (`updateDocumentSecurityOrigin`), which 2.52.6 doesn't have. To be ported by hand in
   `WebFrameProxy::didCommitLoad()`: with `SecurityPolicy::shouldInheritSecurityOriginFromOwner(url())` take the parent's origin, or the opener's
   without a parent, for the page and for the frame alike; and nothing for a frame that's sandboxed without allow-same-origin. The second half
   makes the check stricter than 2.52.6 has it today, as in 2.54.
2. **A worker that a frame from another site has registered** (WebKit bug 322329, b58727688aba, and 327119, df32176fb0e9, which corrects it:
   by domain, not by site). In neither 2.52 nor 2.54.5. Such a worker belongs to the page's site but speaks for the frame's. With 0301 it's
   right where the same process has loaded that frame, and wrong where the worker runs in another one: a page of the same site, or a process of
   its own. The mend is a list of the domains a process was made a worker's host for. It changes WebProcessProxy.h, which 96 files include.

Test: `scripts/tests/browser-frame-locks.py` has the case of 0301. Both of these would be further kinds of page in it.

## Such an end isn't the compiler's

compiler.h counts every page that ends with the compiler on against the compiler, unless it was for want of memory: the first time it rests until the
Browser is opened again, the second time within a week it's off until the next engine. An end by the window is counted too, and wrongly. On a site
with this fault the compiler would have been off after the second time, and pages slower, for nothing.

What the compiler does wrong ends in one of the six signals lastwords.h listens to, or, if even its handler fails, in a signal other than 9.
So, when a page has ended (`on_crashed`):

- signal 9, no last word, and neither the kernel's memory killer nor standstill.h: don't count it (`compiler_crashed`), and leave the scripts kept
  on disk where they are (`kept_crashed`). The page is opened once more by itself, as now, but with the compiler as it was; if it ends so again
  within two minutes, the usual notice.
- the signal isn't known (`ends_status()` says no: a kernel without PIDFD_INFO_EXIT): as now.

`ends_status()` is asked 1.5 s after the end today, for the note. Here it's needed at once: ask every 10 ms, for 200 ms at most. Whether it's
known by then on a G4 has to be measured first.
One way is left in which the compiler could be at fault: code that's wrong but doesn't crash might make the page send nonsense. The note would still show
the end, only the compiler wouldn't be switched off for it.

And the note could say which message it was. WebKit has a line for that ("Received an invalid message ..."), but our engine is built without such lines.
