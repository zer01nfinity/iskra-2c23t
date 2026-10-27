// Renders docs/manual/manual.html to PDF with Electron's Chromium:
//   make manual   (or: cd apps/desktop && npx electron ../../docs/manual/build.js [out.pdf])
const { app, BrowserWindow } = require('electron');
const fs = require('fs');
const path = require('path');

const out = path.resolve(process.argv.find((a) => a.endsWith('.pdf')) || path.join(__dirname, '..', 'OpenScope-F2C23T-manual-uk.pdf'));

app.whenReady().then(async () => {
  const win = new BrowserWindow({ show: false, webPreferences: { sandbox: true, javascript: false } });
  await win.loadFile(path.join(__dirname, 'manual.html'));
  const pdf = await win.webContents.printToPDF({
    printBackground: true,
    preferCSSPageSize: true,
    displayHeaderFooter: true,
    headerTemplate: '<span></span>',
    footerTemplate: '<div style="width:100%;font-size:7.5px;color:#8a949e;padding:0 15mm;display:flex;justify-content:space-between;font-family:Helvetica,Arial"><span>OpenScope F2C23T · посібник користувача · v2026.10.1-u8</span><span><span class="pageNumber"></span> / <span class="totalPages"></span></span></div>',
  });
  fs.writeFileSync(out, pdf);
  console.log(`${out} (${(pdf.length / 1024).toFixed(0)} KB)`);
  app.quit();
});
