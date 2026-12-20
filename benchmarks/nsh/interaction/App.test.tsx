import { open, test } from "nsh/test";
test("fifty UI button interactions", async () => {
  const app = await open("./App.tsx", {platform:"windows",width:960,height:720});
  await app.waitFor("id:edit");
  const times = [];
  for (let i = 0; i < 50; i++) {
    const t0 = Date.now();
    await app.press("id:edit");
    times.push(Date.now() - t0);
    await app.waitFor(i % 2 ? "text:value:Hello world" : "text:value:xHello world");
  }
  console.log("LAT_JSON:" + JSON.stringify(times));
});
