// SPDX-License-Identifier: Apache-2.0
// Beads data uses native Dolt federation on the same Git origin; JSONL is a viewer export.
import {execFileSync,spawnSync} from 'node:child_process';
import path from 'node:path';
import {existsSync} from 'node:fs';
const git=(...args)=>execFileSync('git',args,{encoding:'utf8'}).trim();
const common=git('rev-parse','--path-format=absolute','--git-common-dir');
const root=path.dirname(common); // linked worktrees use the primary checkout's one task database
process.chdir(root);
function run(command,args){const r=spawnSync(command,args,{stdio:'inherit',env:process.env,killSignal:'SIGKILL',timeout:command==='bv'&&args.length===0?0:60000});if(r.error)throw r.error;if(r.status!==0)process.exit(r.status??1);}
const mode=process.argv[2]??'start';
if(!['start','sync','export','view','triage'].includes(mode))throw Error('Usage: node scripts/beads.mjs start|sync|export|view|triage');
if(!existsSync('.beads/embeddeddolt')&&!existsSync('.beads/dolt')){
 run('bd',['init','--non-interactive','--init-if-missing','--skip-agents','--skip-hooks','--prefix','lvp']);
}
if(mode!=='export')run('bd',['sync','--no-adopt','--json']); // fail closed on remote/network/conflict errors
run('bd',['export','-o','.beads/issues.jsonl']);
if(mode==='start'){run('bd',['prime']);run('bd',['ready']);run('bv',['--robot-triage']);}
if(mode==='triage')run('bv',['--robot-triage']);
if(mode==='view')run('bv',[]); // human-only entry point, never launch from an Agent
