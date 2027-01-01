"""Disabled entry point.

NEXUS is the only consumer of the shared Mercury queue. This process is not
on NEXUS and has no individual identity, so it does not poll, delete, or
create queue traffic. GH-CP owns the reusable client.
"""
import sys


def main(argv):
    del argv
    print("refusing: not the NEXUS consumer; the shared Mercury queue will not be polled", file=sys.stderr)
    return 2


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
