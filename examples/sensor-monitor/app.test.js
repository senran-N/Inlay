import {test, expect} from "inlay:test";
export {render} from "./app.tsx";

test("receive samples and filter the virtual probe list", async t => {
  await t.expectAudit([{query:{id:"filter"},minSize:32},{query:{id:"receive"},minSize:32}]);
  expect((await t.find({text: "10000 matching probes"})).found).toBeTruthy();
  expect((await t.find({text: "Waiting for first sample"})).found).toBeTruthy();
  await t.click({id: "receive"});
  expect((await t.find({text: "Latest sequence: 1"})).found).toBeTruthy();
  expect((await t.find({text: "23.1"})).found).toBeTruthy();
  await t.type({id: "filter"}, "09998");
  expect((await t.find({text: "1 matching probe"})).found).toBeTruthy();
  expect((await t.find({text: "Probe 09998"})).found).toBeTruthy();
  await t.click({id: "receive"});
  expect((await t.find({text: "Samples received: 2"})).found).toBeTruthy();
  expect((await t.find({text: "Probe 09998"})).found).toBeTruthy();
  expect((await t.find({text: "27.5"})).found).toBeTruthy();
  await t.type({id:"filter"}, "x");
  expect((await t.find({text:"No matching probes"})).found).toBeTruthy();
  await t.click({id:"reset"}); await t.settle();
  expect((await t.find({text:"10000 matching probes"})).found).toBeTruthy();
  expect((await t.frame(30)).idleJsTicks).toBe(0);
});
