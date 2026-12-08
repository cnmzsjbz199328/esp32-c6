#!/usr/bin/env python3
"""Self-paced L1 visual check. Enter advances; r replays; q quits. No reset.
Run with the ESP32 venv; no other process may own the serial port.
"""
import argparse
import threading
import time
import serial


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', default='/dev/cu.usbmodem21201')
    args=parser.parse_args()
    port=serial.Serial()
    port.port,port.baudrate,port.timeout=args.port,115200,0.1
    port.dtr,port.rts=True,False
    port.open()
    port.dtr=False
    stop=threading.Event()

    def reader():
        while not stop.is_set():
            data=port.read(4096)
            if data:
                print(data.decode('utf-8','replace'),end='',flush=True)

    thread=threading.Thread(target=reader,daemon=True)
    thread.start()
    try:
        commands=['marker 0','marker 1','marker 2','marker 3','marker 4','marker 5','marker 6','marker 7',
                  'progress 50','progress 100','busy','flash ok','flash bad','alert','breathe']
        for command in commands:
            while True:
                print('\nShowing '+command+'. Physical button cancels debug. No timed advance.',flush=True)
                port.write((':ledfx '+command+'\n').encode())
                time.sleep(0.05)
                port.write(b':led\n')
                answer=input('Enter = next, r = replay, q = quit: ').strip().lower()
                if answer=='q': return
                if answer!='r': break
    finally:
        port.write(b':ledfx off\n')
        time.sleep(0.1)
        stop.set()
        thread.join(1)
        port.close()


if __name__=='__main__':
    main()
