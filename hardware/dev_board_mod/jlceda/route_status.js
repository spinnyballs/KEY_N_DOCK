const a = __CLI__.args;
const s = await eda.pcb_Document.getAutoJobStatus(a.jobId);
let log = null; if (a.log) { const l = await eda.pcb_Document.getAutoJobLog(a.jobId); log = JSON.stringify(l).slice(-1500); }
return { s, log };
