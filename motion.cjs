// RobotLock Motion Personal Use License 1.0. Copyright 2026 Priyanshu Raj.
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
// Only the bundled local application is executable. Input CSV is read as data.
const src = fs.readFileSync(path.join(__dirname,'RobotLock-Motion.html'),'utf8');
const core = src.split('<script id="motion-core">')[1].split('</script>')[0];
const Motion = vm.runInNewContext(core+'\nMotion');
module.exports = Motion;
if (require.main===module) {
 try {
   const [file,l,m,limit] = process.argv.slice(2);
   if(process.argv.length!==6 || !limit.trim() || !Number.isFinite(+limit) || +limit<0)
     throw Error('Usage: node motion.cjs pairs.csv link1_mm link2_mm max_gap_mm');
   if(fs.statSync(file).size>3000000)throw Error('Input exceeds 3 MB');
   const rows=Motion.parse(fs.readFileSync(file,'utf8'));
   const r=Motion.compare(rows,+l,+m);
   const pass=r.max<=Number(limit)+1e-9;
   console.log(JSON.stringify({status:pass?'WITHIN_LIMIT':'REVIEW',frames:rows.length,peak_mm:r.max,peak_ms:rows[r.peak][0],rms_mm:r.rms,limit_mm:+limit},null,2));
   process.exitCode=pass?0:1;
 }catch(e){console.error(JSON.stringify({status:'INVALID',reason:e.message}));process.exitCode=2}
}
