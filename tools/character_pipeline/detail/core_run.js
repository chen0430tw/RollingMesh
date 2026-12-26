// node core_run.js core.js model.moc3 poses.json out.json
const fs=require('fs'),[,,core,moc,poses,out]=process.argv;
const C=new Function('process','require','module','exports',fs.readFileSync(core,'utf8')+';return Live2DCubismCore;')(undefined,undefined,undefined,undefined);
setTimeout(()=>{
 C.Logging.csmSetLogFunction(m=>console.log('CORE LOG',m));
 const v=C.Version.csmGetVersion();console.log('core',(v>>>24)+'.'+((v>>16)&255)+'.'+(v&65535),'latest moc',C.Version.csmGetLatestMocVersion());
 const b=fs.readFileSync(moc),ab=b.buffer.slice(b.byteOffset,b.byteOffset+b.length);
 console.log('moc version',new DataView(ab).getUint8(4),'consistency',C.Moc.prototype.hasMocConsistency.call({},ab));
 const m=C.Moc.fromArrayBuffer(ab);if(!m){console.log('MOC REFUSED');process.exit(1)}
 const k=C.Model.fromMoc(m);if(!k){console.log('MODEL REFUSED');process.exit(1)}
 const d=k.drawables,p=k.parameters;console.log('canvas',JSON.stringify(k.canvasinfo),'params',p.count,'parts',k.parts.count,'drawables',d.count);
 const res={ids:d.ids,params:p.ids,min:[...p.minimumValues],max:[...p.maximumValues],def:[...p.defaultValues],tex:[...d.textureIndices],flags:[...d.constantFlags],masks:d.masks.map(x=>[...x]),idx:d.indices.map(x=>[...x]),uv:d.vertexUvs.map(x=>[...x]),poses:[]};
 for(const q of JSON.parse(fs.readFileSync(poses))){for(let i=0;i<p.count;i++)p.values[i]=q[p.ids[i]]??p.defaultValues[i];k.update();
  res.poses.push({pos:d.vertexPositions.map(x=>[...x]),op:[...d.opacities],order:[...(d.renderOrders||k.renderOrders||k.getRenderOrders())],vis:[...d.dynamicFlags].map(f=>f&1)});d.resetDynamicFlags()}
 fs.writeFileSync(out,JSON.stringify(res));console.log('OK poses',res.poses.length);k.release();m._release();
},500);
