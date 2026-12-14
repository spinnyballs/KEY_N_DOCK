// Headless screenshots of each concept into ../preview/concepts/
const path = require("path");
const { chromium } = require("playwright");
const html = "file://" + path.resolve(__dirname, "../out/key_housing_concepts.html");
const shots = [];
for (const c of ["A", "B", "B2", "C", "D"]) {
  shots.push([`${c}_front`, `c=${c}&view=front`], [`${c}_back`, `c=${c}&view=back&norefs=1`], [`${c}_exploded`, `c=${c}&view=front&explode=16&r=230`]);
}
for (const c of ["B", "B2"]) shots.push([`${c}_bottom`, `c=${c}&view=bottom&norefs=1`], [`${c}_side`, `c=${c}&view=side&norefs=1`], [`${c}_exploded_back`, `c=${c}&view=back&explode=16&r=230`]);
shots.push(["B3_back_open", "c=B3&view=back&hide=door"], ["B3_exploded_back", "c=B3&view=back&explode=16&r=230"], ["B2_back_open", "c=B2&view=back&hide=door"]);
shots.push(["D_open", "c=D&view=front&open=180&ty=62&r=300"], ["D_open_back", "c=D&view=back&open=180&norefs=1&ty=62&r=300"]);
(async () => {
  const b = await chromium.launch({ args: ["--use-gl=swiftshader", "--enable-unsafe-swiftshader"] });
  const pg = await b.newPage({ viewport: { width: 700, height: 900 }, deviceScaleFactor: 1 });
  for (const [n, q] of shots) {
    await pg.goto(html + "?noui=1&" + q);
    await pg.waitForFunction(() => window.KND_READY);
    await pg.waitForTimeout(400);
    await pg.screenshot({ path: path.resolve(__dirname, "../preview/concepts", n + ".png") });
  }
  await b.close();
})();
