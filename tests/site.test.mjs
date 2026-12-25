import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import { startEngine } from "../site/engine.js";

const site = new URL("../site/", import.meta.url), names = readFileSync(new URL("characters.txt", site), "utf8");
const start = () => startEngine(readFileSync(new URL("engine.wasm", site)), names);
const code = (c) => c.codePointAt(0);

test("it finds characters in three page reads", async () => {
  const db = await start();
  assert.equal(db.entries, 47593);
  for (const [c, name] of [["₹", "INDIAN RUPEE SIGN"], ["क", "DEVANAGARI LETTER KA"], ["A", "LATIN CAPITAL LETTER A"], ["😀", "GRINNING FACE"], ["中", null]]) {
    const { result, pages, error } = db.find(code(c));
    assert.deepEqual([result, pages.length, error], [name, 3, ""], c);
  }
  assert.deepEqual(db.find(code("₹")).pages.map(([, fromDisk]) => fromDisk), [0, 0, 0], "the second time they're all in memory");
});

test("a full page splits in two, and becomes one again", async () => {
  const db = await start(), leaves = () => db.layout().children.flatMap((b) => b.children).length, before = leaves();
  assert.equal(db.save(0xe001, "A record of your own").result, true);
  assert.equal(leaves(), before + 1);
  db.drop(0xe001);
  assert.equal(leaves(), before);
});

test("every confirmed record survives 500 power cuts", async () => {
  const db = await start();
  db.save(0xe000, 'Something to keep, with "quotes" and ₹');
  for (let i = 0; i < 500; i++) {
    const { result, error } = db.pullThePlug(0x200000 + i * 200, (i * 7) % 260, i * 31);
    assert.equal(error, "");
    assert.ok(result.good, `power cut ${i}: ${JSON.stringify(result)}`);
  }
  assert.equal(db.find(0xe000).result, 'Something to keep, with "quotes" and ₹');
  assert.equal(db.find(code("क")).result, "DEVANAGARI LETTER KA");
});
