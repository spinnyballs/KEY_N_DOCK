const cur = await eda.pcb_Drc.getCurrentRuleConfiguration();
const c = cur.config;
return { name: cur.name ?? cur.configName, keys: Object.keys(cur), top: Object.keys(c), track: JSON.stringify(c.Physics.Track).slice(0,600), via: JSON.stringify(c.Physics['Via Size']).slice(0,500), safe: JSON.stringify(c.Spacing['Safe Spacing']).slice(0,1500), other: JSON.stringify(c.Spacing['Other Spacing']).slice(0,600) };
