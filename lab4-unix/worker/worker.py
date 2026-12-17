import json
import os
import signal
import time
from confluent_kafka import Consumer, KafkaException

KAFKA = os.getenv("KAFKA_BOOTSTRAP_SERVERS", "kafka:9092")
GROUP = os.getenv("KAFKA_GROUP_ID", "lab-group")
TOPIC = "tasks"

running = True


def handle_signal(signum, frame):
    global running
    sig_name = signal.Signals(signum).name
    print(f"[worker] received {sig_name}, finishing current task...", flush=True)
    running = False


signal.signal(signal.SIGTERM, handle_signal)
signal.signal(signal.SIGINT, handle_signal)


def process_task(task_id: str, data: dict):
    print(f"[worker] started {task_id}: {data}", flush=True)
    time.sleep(2)
    print(f"[worker] finished {task_id}", flush=True)


def main():
    consumer = Consumer({
        "bootstrap.servers": KAFKA,
        "group.id": GROUP,
        "auto.offset.reset": "earliest",
        "enable.auto.commit": False,
    })
    consumer.subscribe([TOPIC])
    print(f"[worker] started, group={GROUP}", flush=True)

    try:
        while running:
            msg = consumer.poll(timeout=1.0)
            if msg is None:
                continue
            if msg.error():
                raise KafkaException(msg.error())

            task_id = msg.key().decode("utf-8") if msg.key() else ""
            data = json.loads(msg.value().decode("utf-8"))

            process_task(task_id, data)

            consumer.commit(message=msg, asynchronous=False)
    finally:
        print("[worker] closing consumer...", flush=True)
        consumer.close()
        print("[worker] stopped cleanly", flush=True)


if __name__ == "__main__":
    main()
