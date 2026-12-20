import { open, test } from "nsh/test";
test("merge and split C and D through UI buttons", async () => {
  const app = await open("./App.tsx");
  await app.waitFor("text:C");
  await app.press("id:merge");
  await app.waitFor("text:merged");
  await app.press("id:split");
  await app.waitFor("text:split");
});
