package org.nitrokart2.manager;
import android.animation.ValueAnimator;
import android.app.ActivityManager;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.View;
import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.security.MessageDigest;
import java.util.Random;

final class LocalArt {
    static Bitmap[] load(File base,File cache)throws Exception {
        return new Bitmap[]{
        read(base,cache,"data.vfs",52159158,11340,0,0,"75644ac00d0ade9bc321d66bc1904bdfda2960e2462dabc99a96a32ae49c9565"),
        read(base,cache,"data.vfs",19007972,13326,0,0,"df2d3dd6cd3bb85c9662b1c262f6451d876246c3fbc4161673059adab26758a2"),
        read(base,cache,"data.vfs",37009181,14179,0,0,"9289e368d2339e407c7a578011426cc1edfafa1f5ffde202b6aa1929b1eba92a"),
        read(base,cache,"data.vfs",51374383,12537,0,0,"b263d1113ff483c17c2d89bd5755cd8ba25d842c95ce9eb22fbaafdfe2fd6bdc"),
        read(base,cache,"data.vfs",31115704,10338,0,0,"b22cae45c35b4b47b4b1c8df15b7ba232aa171f9e2c95c65815ab8ad4ef51079"),
        read(base,cache,"data.vfs",42284448,12049,0,0,"2f0c155260ca949c84e0cad51789931000314c5e8e11c8df504627242df6eb46"),
        read(base,cache,"data.vfs",19741852,2001,0,0,"02517089b5b1cfd79488b5205cef341841f0a1c2f482a2ac704c3f3c19bc65c5"),
        read(base,cache,"data.vfs",18167964,2322,0,0,"160f8ab96dde97ef109374fbb5be61a300ec34123f23e0842f117ce9f477c5db"),
        read(base,cache,"data.vfs",9456,22138,0,0,"937060736f5b16afe2f195bc05164e13ddc1b8f21f79289e2edc0e549a24553f"),
        read(base,cache,"data.vfs",11279716,23877,0,0,"96d0b5f7068e9c125c4f78db4124032d7b2f0df9d6af91280d52cc8c72219bd8"),
        read(base,cache,"data.vfs",42094087,19862,0,0,"a76109c4cfa92aabd3febc6d15045ce8a8afdd8bac25291e6295679a79132423"),
        read(base,cache,"data.vfs",52453279,21059,0,0,"d792355dc1f0709efbbe0e7a47421877a2b42e320073bb9c7d7ff4c3880e71c1"),
        read(base,cache,"data.vfs",58081389,21245,0,0,"2f1872d027ed0cd16390f42597b4bd64cc004ec70b0cfcbae63c6ed984e58153"),
        read(base,cache,"data.vfs",63110964,20657,0,0,"0da939ecd36bbf6be17de9c3beb8f69526c820379ff8d4db431e27b4635df81e")
        };
    }
    static Bitmap read(File base,File cache,String name,int offset,int size,int w,int h,String hash)throws Exception{
        if(Thread.interrupted())throw new InterruptedException();
        byte[] b=new byte[size];
        try(RandomAccessFile f=new RandomAccessFile(new File(base,name),"r")){
            f.seek(offset);f.readFully(b);
        }
        byte[] digest=MessageDigest.getInstance("SHA-256").digest(b);
        for(int i=0;i<32;i++)if((digest[i]&255)!=Integer.parseInt(hash.substring(i*2,i*2+2),16))throw new IOException(name);
        if(w==0){
            Bitmap image=BitmapFactory.decodeByteArray(b,0,size);
            if(image==null)throw new IOException(name);
            return image;
        }
        File cached=new File(cache,"living1-"+hash);
        if(cached.length()==w*h*4+32){
            byte[] data=new byte[w*h*4],check=new byte[32];
            try(RandomAccessFile f=new RandomAccessFile(cached,"r")){
                f.readFully(check);f.readFully(data);
                if(MessageDigest.isEqual(check,MessageDigest.getInstance("SHA-256").digest(data))){
                    Bitmap result=Bitmap.createBitmap(w,h,Bitmap.Config.ARGB_8888);
                    result.copyPixelsFromBuffer(java.nio.ByteBuffer.wrap(data));return result;
                }
            }catch(IOException ignored){}
        }
        byte[] rgba=new byte[w*h*2];
        if(b.length==rgba.length)rgba=b;
        else{
            int pos=0;
            for(int j=12;j<b.length;){
                int n=b[j++]&255,v=b[j++]&255;
                if(n>0){java.util.Arrays.fill(rgba,pos,pos+n,(byte)v);pos+=n;}
                else{System.arraycopy(b,j,rgba,pos,v);pos+=v;j+=v;}
            }
            if(pos!=rgba.length)throw new IOException(name);
        }
        int[] pixels=new int[w*h];
        for(int j=0;j<pixels.length;j++){
            int v=(rgba[2*j]&255)|((rgba[2*j+1]&255)<<8);
            pixels[j]=((v&15)*17<<24)|((v>>12)*17<<16)|(((v>>8)&15)*17<<8)|((v>>4)&15)*17;
        }
        Bitmap result=Bitmap.createBitmap(pixels,w,h,Bitmap.Config.ARGB_8888);
        try{
            byte[] data=new byte[w*h*4];result.copyPixelsToBuffer(java.nio.ByteBuffer.wrap(data));
            File temp=File.createTempFile("living","part",cache);
            try(java.io.FileOutputStream stream=new java.io.FileOutputStream(temp)){
                stream.write(MessageDigest.getInstance("SHA-256").digest(data));stream.write(data);
            }
            if(!temp.renameTo(cached))temp.delete();
        }catch(IOException ignored){}
        return result;
    }
}
