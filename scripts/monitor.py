"""Read a Linux serial console without toggling the board's reset/boot lines."""
import os
import select
import sys
import termios
import tty


def monitor(port):
    # pyserial changes DTR and RTS sequentially, briefly asserting EN on CORE.
    # Leave the CDC ACM driver's paired line state untouched during open/close.
    fd = os.open(port, os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
    keyboard = sys.stdin.isatty()
    try:
        tty.setraw(fd)
        settings = termios.tcgetattr(fd)
        settings[2] &= ~termios.CRTSCTS
        settings[2] |= termios.CLOCAL | termios.CREAD
        settings[4] = settings[5] = termios.B115200
        termios.tcsetattr(fd, termios.TCSANOW, settings)
        inputs = [fd]
        if keyboard:
            original = termios.tcgetattr(0)
            tty.setcbreak(0)
            inputs.append(0)
        try:
            while True:
                ready, _, _ = select.select(inputs, [], [])
                if 0 in ready and os.read(0, 1) in (b'', b'\x1d'):
                    break
                if fd in ready:
                    data = os.read(fd, 4096)
                    if not data:
                        sys.exit('Serial device disconnected')
                    sys.stdout.buffer.write(data)
                    sys.stdout.buffer.flush()
        finally:
            if keyboard:
                termios.tcsetattr(0, termios.TCSANOW, original)
    finally:
        os.close(fd)


if __name__ == '__main__':
    try:
        monitor(sys.argv[1])
    except KeyboardInterrupt:
        pass
