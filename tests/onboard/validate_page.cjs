/* Independent C-JSON to actual page validator contract check. */
const fs = require('fs');
const vm = require('vm');
const path = require('path');
const dashboard = fs.readFileSync(path.resolve(__dirname, '../../testbench/as5600_onboard/main/web/dashboard.js'), 'utf8');
const context = {module: {exports: {}}, AbortController};
new vm.Script(dashboard).runInNewContext(context);
const cases = JSON.parse(fs.readFileSync(0, 'utf8'));
const failures = [];
for (const test of cases) {
    let accepted = false;
    try { context.module.exports.validate(test.body); accepted = true; } catch (_) {}
    if (accepted !== test.accept) failures.push({case: test.name, accepted, expected: test.accept});
}
process.stdout.write(JSON.stringify({cases: cases.length, failures}));
if (failures.length) process.exitCode = 1;
