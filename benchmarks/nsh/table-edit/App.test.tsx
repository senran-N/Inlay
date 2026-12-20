import { expect, open, test } from "nsh/test";
test("insert rows into the table", async () => {
  const app = await open("./App.tsx");
  await app.waitFor("text:rows:41");
  await app.press("id:edit");
  await app.waitFor("text:rows:42");
  await app.press("id:edit");
  await app.waitFor("text:rows:43");
});
