import json
import os
import threading
import uuid

import uvicorn
from confluent_kafka import Consumer, Producer
from fastapi import FastAPI

KAFKA = os.getenv("KAFKA_BOOTSTRAP_SERVERS", "kafka:9092")
GROUP = os.getenv("KAFKA_GROUP_ID", "lab-group")
TOPIC = "tasks"

app = FastAPI()
producer = Producer({"bootstrap.servers": KAFKA})


@app.post("/submit")
def submit(payload: dict):
    task_id = str(uuid.uuid4())
    producer.produce(TOPIC, key=task_id, value=json.dumps(payload))
    producer.flush()
    return {"status": "queued", "task_id": task_id}


def consume_loop():
    """Фоновый поток: каждый контейнер-реплика читает свою долю сообщений."""
    consumer = Consumer({
        "bootstrap.servers": KAFKA,
        "group.id": GROUP,
        "auto.offset.reset": "earliest",
    })
    consumer.subscribe([TOPIC])
    print(f"[worker] started, group={GROUP}", flush=True)
    while True:
        msg = consumer.poll(1.0)
        if msg is None:
            continue
        if msg.error():
            print("kafka error:", msg.error(), flush=True)
            continue
        data = json.loads(msg.value())

        print(f"[worker] processed {msg.key()}: {data}", flush=True)


@app.on_event("startup")
def start_consumer():
    threading.Thread(target=consume_loop, daemon=True).start()


if __name__ == "__main__":
    uvicorn.run(app, host="0.0.0.0", port=8000)
