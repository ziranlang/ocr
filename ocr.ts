import { parseJson, service } from "ziran";

export interface Word {
  text: string;
  x: number;
  y: number;
  w: number;
  h: number;
  conf: number;
}

export interface Ink {
  width: number;
  height: number;
  paths: string[];
}

export interface Block {
  date: string;
  text: string;
  ink: Ink[];
}

export interface Status {
  state: string;
  reason: string;
  text?: string;
  words?: Word[];
  blocks?: Block[];
}

const reader = service("ocr");
const geometry = service("ocr-geometry");

function send(
  transport: (s: string) => string | undefined,
  body: Record<string, unknown>
): Status {
  const reply = transport(JSON.stringify(body));
  const parsed = reply === undefined ? undefined : parseJson(reply);
  if (
    !parsed ||
    !parsed.ok ||
    parsed.value === null ||
    typeof parsed.value !== "object"
  ) {
    return { state: "unavailable", reason: "engine" };
  }
  const value = parsed.value as Status;
  return {
    ...value,
    state: typeof value.state === "string" ? value.state : "error",
    reason: typeof value.reason === "string" ? value.reason : ""
  };
}

export function recognize(image: number, rotation = 0): Status {
  return send(reader, { op: "recognize", image, rotation });
}

export function poll(): Status {
  return send(reader, { op: "poll" });
}

export function cancel(): Status {
  return send(reader, { op: "cancel" });
}

export function extract(image: number, words: Word[], rotation = 0): Status {
  return send(geometry, { image, words, rotation });
}
