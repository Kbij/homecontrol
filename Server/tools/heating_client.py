#!/usr/bin/env python3
"""Test client for HEATING_PROTOCOL.md: simulates a sensor, or shows and changes the rooms.

  heating_client.py HOST sensor AABBCCDDEEFF 20.5 [--interval 30] [--count 1]
  heating_client.py HOST watch
  heating_client.py HOST send '{"type":"setTemperature","roomId":"AABBCCDDEEFF","setTemperature":21}'
"""
import argparse, json, socket, time

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument("host")
parser.add_argument("--port", type=int, default=5679)
commands = parser.add_subparsers(dest="command", required=True)
sensor = commands.add_parser("sensor")
sensor.add_argument("id")
sensor.add_argument("temperature", type=float)
sensor.add_argument("--interval", type=float, default=30)
sensor.add_argument("--count", type=int, default=1)
commands.add_parser("watch")
send = commands.add_parser("send")
send.add_argument("json")
args = parser.parse_args()

connection = socket.create_connection((args.host, args.port), timeout=10)
lines = connection.makefile("r", encoding="utf-8", newline="\n")

def ask(text):
    connection.sendall(text.encode() + b"\n")
    show()

def show():
    line = lines.readline()
    if not line:
        raise SystemExit("connection closed by server")
    print(time.strftime("%H:%M:%S"), line.strip(), flush=True)

if args.command == "sensor":
    for seq in range(args.count):
        if seq:
            time.sleep(args.interval)
        ask(json.dumps({"type": "temperature", "sensorId": args.id, "seq": seq, "temperature": args.temperature}))
elif args.command == "send":
    ask(args.json)
else:
    ask('{"type":"subscribe"}')
    while True:
        try:
            show()
        except TimeoutError:
            # makefile can't be used after a timeout
            lines = connection.makefile("r", encoding="utf-8", newline="\n")
            ask('{"type":"ping"}')
