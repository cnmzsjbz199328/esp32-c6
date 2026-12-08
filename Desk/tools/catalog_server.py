#!/usr/bin/env python3
"""Reference catalog server for the local network (not for public deployment).

  python Desk/tools/catalog_server.py build/catalog --port 8765 [--delay-ms 0]
         [--truncate pkgs/] [--drop catalog.json] [--missing catalog.json.sig]

Serves a directory made by `catalog.py publish`. Fault injection for G5/G6
tests (each takes a path substring; matching requests are affected):
  --truncate  send the headers and half the body, then close
  --drop      close the connection without any response
  --missing   answer 404
  --delay-ms  sleep before every response (timeouts)
Every request is logged with its outcome, so tests can line up with the device log.
"""
import argparse
import functools
import http.server
import os
import socketserver
import time


class Handler(http.server.SimpleHTTPRequestHandler):
    opts = None

    def log_message(self, fmt, *args):
        print("[catalog_server] %s %s" % (self.address_string(), fmt % args), flush=True)

    def do_GET(self):
        o = self.opts
        path = self.path.lstrip("/")
        if o.delay_ms:
            time.sleep(o.delay_ms / 1000)
        if o.drop and o.drop in path:
            self.log_message("DROP %s", path)
            self.close_connection = True
            return
        if o.missing and o.missing in path:
            return self.send_error(404, "missing (fault injection)")
        if o.truncate and o.truncate in path:
            full = os.path.join(self.directory, path)
            if os.path.isfile(full):
                data = open(full, "rb").read()
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Content-Type", "application/octet-stream")
                self.end_headers()
                self.wfile.write(data[: len(data) // 2])
                self.wfile.flush()
                self.log_message("TRUNCATED %s at %d of %d bytes", path, len(data) // 2, len(data))
                self.close_connection = True
                return
        return super().do_GET()


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--host", default="0.0.0.0", help="bind address (LAN only; never expose publicly)")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--delay-ms", type=int, default=0)
    ap.add_argument("--truncate", default="")
    ap.add_argument("--drop", default="")
    ap.add_argument("--missing", default="")
    args = ap.parse_args()
    Handler.opts = args
    handler = functools.partial(Handler, directory=os.path.abspath(args.dir))
    with Server((args.host, args.port), handler) as srv:
        print("[catalog_server] serving %s on %s:%d" % (args.dir, args.host, args.port), flush=True)
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
