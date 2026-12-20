import { open, test } from "nsh/test";
test("resize columns after merging the table header", async () => {
  const app = await open("./App.tsx");
  await app.waitFor("text:A");
  await app.press("id:merge");
  await app.waitFor("text:merged");
  await app.drag("id:perf-editor", { x: 80, y: 0 });
  await app.press("id:read");
  await app.waitFor("text:resized");
});
