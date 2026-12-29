#!/usr/bin/env node
"use strict";

const fs = require("fs");
const vm = require("vm");

class Element {
  constructor(tag = "div") {
    this.tag = tag;
    this.children = [];
    this.listeners = {};
    this.value = "";
    this.text = "";
    this.className = "";
  }

  set textContent(value) {
    this.text = String(value);
    this.children = [];
  }

  get textContent() {
    return this.text + this.children.map(child => child.textContent).join("");
  }

  append(...items) {
    for (const item of items) {
      this.children.push(item);
      if (this.tag === "select" && !this.value && item.value) this.value = item.value;
    }
  }

  replaceChildren(...items) {
    this.text = "";
    this.children = [];
    this.append(...items);
  }

  addEventListener(name, callback) {
    this.listeners[name] = callback;
  }
}

const ids = ["#profile", "#race", "#search", "#rows", "#count", "#selection", "#profile-basis", "#source-version"];
const tags = { "#profile": "select", "#race": "select", "#search": "input", "#rows": "tbody" };
const elements = Object.fromEntries(ids.map(id => [id, new Element(tags[id] || "div")]));
const document = {
  querySelector: id => elements[id],
  createElement: tag => new Element(tag),
  createTextNode: text => ({ textContent: String(text) }),
};

const html = fs.readFileSync(process.argv[2], "utf8");
const match = html.match(/<script>([\s\S]*?)<\/script>/);
if (!match) throw new Error("report has no script");
vm.runInNewContext(match[1], { document });

function assert(condition, message) {
  if (!condition) throw new Error(message);
}

assert(elements["#rows"].children.length === 3, "initial rows were not rendered");
assert(elements["#profile"].value === "Liberty 5-layer", "default profile is not Liberty 5-layer");
assert(elements["#source-version"].textContent === "версия источника не указана",
  "missing source version was inferred or hidden");
elements["#race"].value = "Protoss";
elements["#race"].listeners.change();
assert(elements["#rows"].children.length === 1, "race filter did not reduce rows");
elements["#race"].value = "";
elements["#race"].listeners.change();
elements["#search"].value = "SupplyDepot";
elements["#search"].listeners.input();
assert(elements["#rows"].children.length > 0 && elements["#rows"].children.length < 3,
  `requirement search returned ${elements["#rows"].children.length} rows`);

assert(elements["#selection"].textContent.includes("SupplyDepot"), "selection panel omitted selected ID");
assert(elements["#selection"].textContent.includes("Barracks"), "selection panel omitted inverse Use dependency");
assert(elements["#selection"].textContent.includes("OR alternative"), "selection panel omitted Boolean branch context");
console.log("HTML filter and reverse dependency checks passed");
