'use strict';
const names=['DRUMS','V1','V2','V3','V4'], dock=['PERF',...names,'FX'];
const layouts=['JAM','MUTE','PAT','SCENE','DRUMS','NOTES','FX','USER'];
const tones=['Tone Sweep Time Length Click Level','Cutoff Reso Env Decay Accent Glide',
 'Harmonics Timbre Morph Decay LPG Drive','Harmonics Timbre Morph Decay LPG Drive','Cutoff Reso Env Decay Accent Glide'];
const effects=['Filter','Delay FB','Reverb','Pump','Drive','Delay mix'];
const clip=(n,a=0,b=127)=>Math.min(b,Math.max(a,n));
const letter=i=>'ABCDEFGH'[i];
class Live {
 constructor(){
  this.tracks=names.map((name,i)=>({name,pat:0,next:null,song:false,len:[16,16,12,32,8][i],pos:0}));
  this.steps={};this.bspPosition=0;this.externalBpm=128;this.beat=0; this.running=true; this.bpm=128; this.ext=false;this.target=1;
  this.mutes=0;this.solo=-1;this.scene=0;this.morph=0;this.follow=true;
  this.data={'Filter':64,'Reverb':25,'Delay FB':38};this.pinKeys=false;this.pinKnobs=false;
  this.goto('PERF');
 }
 goto(view,tab='SOUND'){
  this.view=view;this.tab=tab;this.index=names.indexOf(view);
  if(this.index>=0)this.target=this.index;
  this.focus=0;this.followPage();
 }
 followPage(){
  const i=this.index,t=this.tab;
  const keys=this.view==='PERF'?'JAM':i<0?'FX':t==='SEQ'?'PAT':t==='MIX'?'MUTE':i?'NOTES':'DRUMS';
  if(!this.keys||this.follow&&!this.pinKeys)this.keys={name:keys,track:this.target};
  const page=this.view==='PERF'||this.view==='FX'?effects:
   i<0?[1,2,3,4,5,6].map(n=>this.view+' '+n):
   (t==='MIX'?'Level Pan Send':t==='SEQ'?(i?'Note Accent Hits':'Velocity Roll Variant'):t==='GRIDS'?'X Y Chaos':tones[i]).split(' ').map(n=>this.view+' '+n);
  this.cards=page;
  if(!this.knobs||this.follow&&!this.pinKnobs){
   this.knobs=page.slice(0,3);
   this.stepTarget=t==='SEQ'?{track:i,index:this.focus}:null;
  }
 }
 pin(part){
  const k=part==='keys'?'pinKeys':'pinKnobs';
  this[k]=!this[k];if(!this[k])this.followPage();
 }
 bsp(n){
  if(n<0||n>22)return;
  this.goto(['PERF','DRUMS','DRUMS','DRUMS','DRUMS','DRUMS','V1','V2','FX','TONAL','MACRO',
   'USER 2','USER 3','USER 4','USER 5','USER 6','V3','V4','PETRI','MOD 1','MOD 2','MOD 3','MOD 4'][n]);
 }
 step(track,index){
  const key=track+'/'+this.tracks[track].pat+'/'+index;
  return this.steps[key]??=(track?[index%4?0:4,0,1]:[index%4?0:2,0,0]);
 }
 val(i){
  if(this.stepTarget){const {track,index}=this.stepTarget;return this.step(track,index)[i]}
  return this.data[this.knobs[i]]??64;
 }
 turn(i,d){
  if(this.stepTarget){
   const {track,index}=this.stepTarget;
   this.step(track,index)[i]=clip(this.val(i)+d,track&&i===2?1:0,(track?[15,1,3]:[3,2,2])[i]);
  }else this.data[this.knobs[i]]=clip(this.val(i)+d);
 }
 pickup(v){
  const k=this.cards[0],value=this.data[k]??64;
  const crossed=(this.bspPosition-value)*(v-value)<=0;
  this.bspPosition=v;
  if(crossed)this.data[k]=v;
  return crossed;
 }
 mute(i){this.mutes^=1<<i}
 launch(i,p){
  const t=this.tracks[i];
  t.next=t.next===p?null:p;
  if(!this.running)this.latch(t);
 }
 latch(t){
  if(t.next!==null){
   t.song=t.next===-1;
   if(!t.song)t.pat=t.next;
   t.next=null;
  }
  if(t.song)t.pat=Math.floor(this.beat/t.len)%4;
 }
 recall(n){
  if(this.running){this.wait=n;this.fade=null}
  else this.start(n);
 }
 start(n){
  this.scene=n;this.wait=null;
  const to={'Filter':64+(n%4)*12,'Delay FB':38+7*n,'Reverb':25+9*n};
  if(this.running&&this.morph)this.fade={to,steps:this.morph*16};
  else Object.assign(this.data,to);
 }
 snap(){
  this.point={data:{...this.data},mutes:this.mutes,solo:this.solo,scene:this.scene,
   tracks:this.tracks.map(({pat,song})=>({pat,song}))};
 }
 revert(){
  if(!this.point)return;
  if(this.running){this.pending=true;return}
  this.restore();
 }
 restore(){
  this.pending=false;this.fade=this.wait=null;
  const {data,mutes,solo,scene,tracks}=this.point;
  Object.assign(this,{data:{...data},mutes,solo,scene});
  tracks.forEach((v,i)=>{const t=this.tracks[i];Object.assign(t,v,{next:null});t.pos%=t.len;this.latch(t)});
 }
 tick(){
  if(!this.running)return;
  this.beat++;
  this.tracks.forEach(t=>{if(++t.pos>=t.len){t.pos=0;this.latch(t)}});
  if(this.beat%16===0){
   if(this.pending)this.restore();
   else if(this.wait!=null)this.start(this.wait);
  }
  if(this.fade){
   for(const [k,v] of Object.entries(this.fade.to))this.data[k]+=Math.round((v-this.data[k])/this.fade.steps);
   if(!--this.fade.steps)this.fade=null;
  }
 }
}
if(typeof module!=='undefined')module.exports={Live};
