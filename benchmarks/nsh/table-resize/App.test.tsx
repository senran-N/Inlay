import { open, test } from "nsh/test";
test("resize the first table column by dragging its divider", async () => {
  const app = await open("./App.tsx");
  await app.waitFor("id:perf-editor");
  await app.drag("id:perf-editor", { x: 80, y: 0 });
  await app.press("id:read");
  await app.waitFor("text:resized");
});
