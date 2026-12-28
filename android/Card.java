package music.gibgob.link;
import android.app.*;
import android.content.*;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.view.WindowManager;
import java.io.*;
import java.util.*;
import java.util.zip.*;

final class Card {
    final Link a;
    final ContentResolver resolver;
    final List<String> synths=new ArrayList<>();
    Uri source;
    boolean busy;
    int count;
    Card(Link host){a=host;resolver=a.getContentResolver();}
    void choose(){
        try{
            String[] names=a.getAssets().list("Synths");
            boolean[] chosen=new boolean[names.length];
            new AlertDialog.Builder(a).setTitle("Add missing synths").setMultiChoiceItems(names,chosen,(d,i,b)->chosen[i]=b)
             .setPositiveButton("Choose Synths folder",(d,i)->{
                if(busy)return;
                synths.clear();
                for(int j=0;j<names.length;j++)if(chosen[j])synths.add(names[j]);
                if(!synths.isEmpty())pick(12);
             }).setNegativeButton("Cancel",null).show();
        }catch(Exception e){a.toast("Could not read bundled synths.");}
    }
    void pick(int id){
        if(busy){a.toast("Wait for the current copy to finish.");return;}
        if(a.active){a.toast("Disconnect MIDI first.");return;}
        a.fileState.setText("Select the "+folder(id)+" folder on your Mini card.");
        a.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE),id);
    }
    String folder(int id){return id==10?"Projects":id==11?"Firmware":"Synths";}
    Uri doc(Uri tree,String id){return DocumentsContract.buildDocumentUriUsingTree(tree,id);}
    Uri root(Uri tree){return doc(tree,DocumentsContract.getTreeDocumentId(tree));}
    String name(Uri u)throws IOException{
        try(Cursor c=resolver.query(u,new String[]{Document.COLUMN_DISPLAY_NAME},null,null,null)){
            if(c==null||!c.moveToFirst())throw new IOException("Folder unavailable");
            return c.getString(0);
        }
    }
    void selected(int id,Uri uri){
        if(busy)return;
        if(id==13){
            if(source==null){a.toast("Choose Projects again.");return;}
            run(()->backup(uri));return;
        }
        if(id<10||id>12)return;
        try{
            if(!folder(id).equalsIgnoreCase(name(root(uri)))){a.fileState.setText("Please choose the "+folder(id)+" folder itself.");return;}
            if(id==10){
                source=uri;
                a.startActivityForResult(new Intent(Intent.ACTION_CREATE_DOCUMENT).setType("application/zip")
                  .addCategory(Intent.CATEGORY_OPENABLE).putExtra(Intent.EXTRA_TITLE,"GibGob-Projects-"+System.currentTimeMillis()+".zip"),13);
                a.fileState.setText("Save the ZIP on your phone, outside Projects.");
            }else{
                if(id==12&&synths.isEmpty()){a.toast("Choose synths again.");return;}
                new AlertDialog.Builder(a).setTitle("Copy to "+folder(id)+"?")
                 .setMessage(id==11?"Copy 0.72m Camera Link for Tracker Mini only. No existing file will be replaced.":"Add "+synths.size()+" synth(s). Existing names will be skipped.")
                 .setPositiveButton("Copy",(d,i)->run(()->install(uri,id))).setNegativeButton("Cancel",null).show();
            }
        }catch(Exception e){a.fileState.setText("Check the card and choose the folder again.");}
    }
    interface Job {String work() throws Exception;}
    void run(Job job){
        busy=true;a.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        a.fileState.setText("Working… Keep the cable connected and the app open.");
        a.io.execute(()->{
            String result;
            try{result=job.work();}catch(Exception e){result="Incomplete. Do not use partial files. "+e.getMessage();}
            String msg=result;
            a.ui.post(()->{busy=false;a.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);a.fileState.setText(msg);});
        });
    }
    interface Visitor{void visit(Uri u,String name,boolean dir,long size)throws Exception;}
    void each(Uri parent,Visitor visitor)throws Exception{
        Uri children=DocumentsContract.buildChildDocumentsUriUsingTree(parent,DocumentsContract.getDocumentId(parent));
        try(Cursor c=resolver.query(children,new String[]{Document.COLUMN_DOCUMENT_ID,Document.COLUMN_DISPLAY_NAME,Document.COLUMN_MIME_TYPE,Document.COLUMN_SIZE},null,null,null)){
            if(c==null||c.getExtras().getBoolean(DocumentsContract.EXTRA_LOADING))throw new IOException("Folder still loading");
            while(c.moveToNext()){
                String n=c.getString(1);
                if(n==null||n.isEmpty()||n.contains("/")||n.contains("\\")||n.equals("..")||n.equals("."))throw new IOException("Invalid filename");
                visitor.visit(doc(parent,c.getString(0)),n,Document.MIME_TYPE_DIR.equals(c.getString(2)),c.isNull(3)?-1:c.getLong(3));
            }
        }
    }
    long stream(InputStream in,OutputStream out)throws IOException{
        if(in==null)throw new IOException("Cannot read card");
        byte[] buf=new byte[32768];long bytes=0;
        for(int n;(n=in.read(buf))!=-1;){out.write(buf,0,n);bytes+=n;}
        return bytes;
    }
    void zip(Uri parent,String prefix,ZipOutputStream out,int depth,Uri dest)throws Exception{
        if(depth>40)throw new IOException("Folder depth limit");
        each(parent,(u,n,dir,size)->{
            String entry=prefix+n;
            if(dir){out.putNextEntry(new ZipEntry(entry+"/"));out.closeEntry();zip(u,entry+"/",out,depth+1,dest);}
            else{
                if(u.getAuthority().equals(dest.getAuthority())&&DocumentsContract.getDocumentId(u).equals(DocumentsContract.getDocumentId(dest)))
                    throw new IOException("Choose phone storage for backup");
                out.putNextEntry(new ZipEntry(entry));
                try(InputStream in=resolver.openInputStream(u)){
                    long bytes=stream(in,out);
                    if(size>=0&&bytes!=size)throw new IOException("Read failed at "+entry);
                }
                out.closeEntry();count++;
            }
        });
    }
    String backup(Uri dest)throws Exception{
        count=0;
        try(ZipOutputStream out=new ZipOutputStream(new BufferedOutputStream(resolver.openOutputStream(dest,"wt")))){
            out.setLevel(1);zip(root(source),"Projects/",out,0,dest);
            if(count==0)throw new IOException("No project files found");
        }
        int checked=0;
        try(ZipInputStream in=new ZipInputStream(new BufferedInputStream(resolver.openInputStream(dest)))){
            byte[] buf=new byte[32768];
            for(ZipEntry e;(e=in.getNextEntry())!=null;){
                while(in.read(buf)!=-1){}
                if(!e.isDirectory())checked++;
            }
        }
        if(checked!=count)throw new IOException("ZIP verification failed");
        return "Backup checked • "+count+" files in Projects. Other folders and unsaved changes are excluded.";
    }
    String install(Uri tree,int id)throws Exception{
        Uri parent=root(tree);
        Set<String> existing=new TreeSet<>(String.CASE_INSENSITIVE_ORDER);
        each(parent,(u,n,d,s)->existing.add(n));
        boolean fw=id==11;
        List<String> names=fw?Collections.singletonList("TrackerMini_GibGob_072m.ptf"):synths;
        int added=0;
        for(String n:names){
            if(existing.contains(n))continue;
            String asset=(fw?"":"Synths/")+n;
            Uri file=DocumentsContract.createDocument(resolver,parent,"application/octet-stream",n);
            if(file==null)throw new IOException("Cannot create "+n);
            try{
                if(!n.equals(name(file)))throw new IOException("Card changed the file name");
                try(InputStream in=a.getAssets().open(asset);OutputStream out=resolver.openOutputStream(file,"wt")){
                    if(stream(in,out)==0)throw new IOException("Empty file");
                }
                try(InputStream ref=new BufferedInputStream(a.getAssets().open(asset));InputStream actual=new BufferedInputStream(resolver.openInputStream(file))){
                    int ch;
                    do{ch=ref.read();if(actual.read()!=ch)throw new IOException("Verification failed for "+n);}while(ch!=-1);
                }
                added++;
            }catch(Exception e){try{DocumentsContract.deleteDocument(resolver,file);}catch(Exception ignored){}throw e;}
        }
        if(fw&&added==1)return "Firmware checked. Safely eject, leave USB storage, then select 0.72m Camera Link in the Mini firmware updater.";
        return added+" copied and checked • "+(names.size()-added)+" already present, left unchanged.";
    }
}
