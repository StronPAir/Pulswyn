#include "../studio.h"
#include <QApplication>
#include <QDialog>
#include <QComboBox>
#include <QPushButton>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QFile>
#include <QThread>
#include <QTimer>
#include <QFileDialog>
#include <cassert>
#include <cstdio>
static void until(std::function<bool()> done){
 QElapsedTimer time;time.start();
 while(!done()){qApp->processEvents();QThread::msleep(15);if(time.elapsed()>60000)qFatal("timeout");}
}
void delay(int ms){QElapsedTimer t;t.start();until([&]{return t.elapsed()>=ms;});}
QPushButton *button(QWidget *w,QString text){
 for(auto b:w->findChildren<QPushButton*>())if(b->text()==text)return b;
 qFatal("Missing action %s",qPrintable(text));
}
int main(int argc,char **argv){
 QApplication a(argc,argv);
 a.setApplicationName("SoundpadValidation");
 a.setOrganizationName("Local");
 a.setQuitOnLastWindowClosed(false);
 QTemporaryDir tmp;
 assert(tmp.isValid());
 QSettings().setValue("record/path",tmp.path());
 auto ext=qEnvironmentVariable("SPN_FORMAT","wav");
 QSettings().setValue("record/format",ext);
 if(ext!="wav"){
   QSettings().setValue("record/trim",true);QSettings().setValue("record/norm",true);
   QSettings().setValue("record/gain",80);QSettings().setValue("record/seconds",1);
 }
 QWidget root;
 QString file;
 const QString label="spn_validation_"+QString::number(a.applicationPid());
 QProcess source;
 source.start("pw-play",{"--target","0","-P","{ node.name="+label+" node.description="+label+" application.name="+label+" node.autoconnect=false node.dont-fallback=true }", qEnvironmentVariable("SPN_CAPTURE_FILE")});
 assert(source.waitForStarted());
 delay(500);
 recordSound(&root,[&](QString f){file=f;});
 auto rec=root.findChild<QDialog*>();
 auto sources=rec->findChild<QComboBox*>();
 until([&]{return button(rec,"Обновить")->isEnabled();});
 int i=sources->findText(label,Qt::MatchContains);
 for(int retry=0;i<10&&i<0;++retry){
   delay(700);
   button(rec,"Обновить")->click();
   until([&]{return button(rec,"Обновить")->isEnabled();});
   i=sources->findText(label,Qt::MatchContains);
 }
 if(i==-1){source.kill();source.waitForFinished();return 2;}
 sources->setCurrentIndex(i);
 assert(sources->currentText().startsWith("Приложение"));
 recordAction(rec,false);
 if(ext!="wav"){
   until([&]{return !file.isEmpty();});
   source.kill();source.waitForFinished(1000);
   assert(file.endsWith("."+ext));
   QProcess verify;verify.start("ffprobe",{"-v","error","-show_entries","format=duration","-of","csv=p=0",file});
   assert(verify.waitForFinished());double length=verify.readAllStandardOutput().trimmed().toDouble();assert(length>.5&&length<1.15);
   fprintf(stderr,"Timer and processed %s OK, %.3f seconds\n",qPrintable(ext),length);return 0;
 }
 delay(1600);
 recordAction(rec,true);delay(250);recordAction(rec,true);delay(900);
 recordAction(rec,false);until([&]{return !file.isEmpty();});
 source.kill();source.waitForFinished(1000);
 QFile wav(file);assert(wav.open(QIODevice::ReadOnly));
 auto data=wav.readAll();assert(data.startsWith("RIFF")&&data.size()>48000&&data.mid(44).count(char(0))<data.size()/2);
 fprintf(stderr,"Application capture and pause OK, %lld bytes\n",(long long)data.size());
 rec->close();delay(150);
 QString output;
 editSound(&root,file,[&](QString f){output=f;});
 auto editor=root.findChild<QDialog*>();
 until([&]{return editor->isEnabled();});
 for(auto action:{"Появление","Затухание","Нормализация","Отменить","Вернуть"}){
 auto b=button(editor,action);assert(b->isEnabled());b->click();until([&]{return editor->isEnabled();});
 fprintf(stderr,"%s OK\n",action);
 }
 QTimer::singleShot(200,[&]{auto d=qobject_cast<QFileDialog*>(a.activeModalWidget());assert(d);d->selectFile(tmp.filePath("edit.wav"));QMetaObject::invokeMethod(d,"accept");});
 button(editor,"Сохранить копию")->click();until([&]{return !output.isEmpty();});
 QFile result(output);assert(result.open(QIODevice::ReadOnly));
 auto copy=result.readAll();assert(copy.size()==data.size()&&copy!=data&&copy.startsWith("RIFF"));
 wav.seek(0);assert(wav.readAll()==data);
 fprintf(stderr,"Separate edited WAV saved, original unchanged\n");
}
