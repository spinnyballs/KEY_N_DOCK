// Headless screenshots of the viewer presets into ../preview/
const { chromium } = require("playwright");
const path = require("path");
const html = "file://" + path.resolve(__dirname, "../out/key_housing_viewer.html");
const shots = [
  ["front", "view=front"], ["back", "view=back"], ["side", "view=side"], ["usb_side", "view=usb"],
  ["bottom_ir", "view=bottom"], ["front_no_lens", "view=front&hide=lens"],
  ["exploded", "view=front&explode=16"], ["exploded_back", "view=back&explode=16"],
  ["section_x0", "view=side&sec=x:0"], ["section_y24", "view=top&sec=y:24"],
  ["section_y44_cap", "view=top&sec=y:44"], ["section_y11_usb", "view=top&sec=y:9.8"],
];
(async () => {
  const b = await chromium.launch({ args: ["--use-gl=swiftshader", "--enable-unsafe-swiftshader"] });
  const pg = await b.newPage({ viewport: { width: 900, height: 900 }, deviceScaleFactor: 1 });
  for (const [n, q] of shots) {
    await pg.goto(html + "?noui=1&" + q);
    await pg.waitForFunction(() => window.KND_READY);
    await pg.waitForTimeout(400);
    await pg.screenshot({ path: path.resolve(__dirname, "../preview", n + ".png") });
  }
  await b.close();
})();
