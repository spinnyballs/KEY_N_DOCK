// Headless screenshots of the viewer presets into ../preview/   node shoot.cjs [name ...]
const { chromium } = require("playwright");
const path = require("path");
const html = "file://" + path.resolve(__dirname, "../out/dock_housing_viewer.html");
const shots = {
  with_key: "view=front", empty: "view=front&hide=key", right_side: "view=right", back: "view=back&hide=key", bottom: "view=bottom&hide=key",
  apart: "view=front&pull=34&dist=1.35", section_middle: "view=side&sec=x:0", section_ir: "view=side&sec=x:7.5&hide=key&dist=0.85",
  section_front: "view=straight&sec=y:39", inside_top: "view=top&hide=key,shell,dpad",
};
(async () => {
  const want = process.argv.slice(2).length ? process.argv.slice(2) : Object.keys(shots);
  const b = await chromium.launch({ args: ["--use-gl=swiftshader", "--enable-unsafe-swiftshader"] });
  await Promise.all([0, 1, 2].map(async (w) => {
    const pg = await b.newPage({ viewport: { width: 1000, height: 800 }, deviceScaleFactor: 1 });
    for (const n of want.filter((_, i) => i % 3 === w)) {
      await pg.goto(html + "?noui=1&" + shots[n]);
      await pg.waitForFunction(() => window.KND_READY);
      await pg.screenshot({ path: path.resolve(__dirname, "../preview", n + ".png") });
    }
  }));
  await b.close();
})();
