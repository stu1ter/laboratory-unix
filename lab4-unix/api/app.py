import json
import os
import uuid

from confluent_kafka import Producer
from fastapi import FastAPI

KAFKA = os.getenv("KAFKA_BOOTSTRAP_SERVERS", "kafka:9092")
TOPIC = "tasks"

app = FastAPI()
producer = Producer({"bootstrap.servers": KAFKA})


@app.post("/submit")
def submit(payload: dict):
    task_id = str(uuid.uuid4())
    producer.produce(TOPIC, key=task_id, value=json.dumps(payload))
    producer.flush()
    return {"status": "queued", "task_id": task_id}
