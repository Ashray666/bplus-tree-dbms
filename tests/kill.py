"""Kills the real program in the middle of its work, over and over, and checks what's left in the real file.

  python3 tests/kill.py ./bplus_dbms 50
"""
import os, random, subprocess, sys, tempfile, threading, time

program, rounds = os.path.abspath(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else 20


def run(database, commands):
    done = subprocess.run([program, database], input="\n".join(commands) + "\n", capture_output=True, text=True)
    return done.stdout.splitlines(), done.stderr


with tempfile.TemporaryDirectory() as folder:
    database, truth, killed = os.path.join(folder, "kill.db"), {}, 0
    for number in range(rounds):
        r = random.Random(number)
        # Outside a transaction, a change is confirmed when the program says so. Its output comes through at once.
        changes = [(r.randrange(2000), None if r.random() < 0.3 else f"round {number} " + "x" * r.randrange(80)) for _ in range(20000)]
        worker = subprocess.Popen([program, database], stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
        said = []
        listener = threading.Thread(target=lambda: said.append(worker.stdout.readall()))

        def feed():
            try:
                for key, value in changes:
                    worker.stdin.write((f"DELETE {key}\n" if value is None else f"INSERT {key} {value}\n").encode())
            except OSError:  # it has been killed
                pass

        feeder = threading.Thread(target=feed)
        listener.start(), feeder.start()
        time.sleep(0.05 + r.random() * 0.25)
        worker.kill()
        worker.wait()
        listener.join(), feeder.join()
        said = said[0].decode().splitlines(keepends=True)
        if said and not said[-1].endswith("\n"):
            said.pop()  # it was killed in the middle of a line
        killed += len(said) < len(changes)

        for key, value in changes[: len(said)]:
            truth.pop(key, None) if value is None else truth.__setitem__(key, value)
        after, errors = run(database, ["CHECK", "RANGE 0 2000"])
        if after[0] != "Everything fits together":
            sys.exit(f"Round {number}: {after[0]} {errors}")
        found = {int(line.split("  ", 1)[0]): line.split("  ", 1)[1] for line in after[1:-1]}
        # The program may have saved a little more than it had time to say
        ahead = dict(truth)
        for key, value in [(None, None)] + changes[len(said) :]:
            if key is not None:
                ahead.pop(key, None) if value is None else ahead.__setitem__(key, value)
            if ahead == found:
                break
        else:
            sys.exit(f"Round {number}: it confirmed {len(said)} changes, and doesn't have them")
        truth = found
    print(f"Killed {killed} times in {rounds} rounds. Every confirmed change was still there")
