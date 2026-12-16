#include "AppController.h"
#include "persistence/Library.h"
#include <QCoreApplication>
#include <QLocale>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

static QString displayLanguage(){
#ifdef Q_OS_WIN
    wchar_t name[LOCALE_NAME_MAX_LENGTH];
    if(LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(),SORT_DEFAULT),name,LOCALE_NAME_MAX_LENGTH,0))
        return QString::fromWCharArray(name);
#endif
    return QLocale::system().uiLanguages().value(0);
}

static void initializeLanguages(){ Q_INIT_RESOURCE(languages); }

namespace scalar {
QString AppController::resolveLocale(const QString& preference,const QString& display){
    const auto tag=preference=="system"?display:preference;
    return tag.toLower().replace('_','-').section('-',0,0)=="pt"?"pt_BR":"en_US";
}

QString AppController::language() const {
    // Backups created before 1.5 have no language key.
    const auto value=library_->setting("language","pt-BR").toString();
    return value=="pt-BR"||value=="en"?value:"system";
}

void AppController::setLanguage(const QString& value){
    if(value!="system"&&value!="pt-BR"&&value!="en")return;
    library_->setSetting("language",value);
    applyLanguage();
    emit preferencesChanged();
    emit changed();
}

void AppController::applyLanguage(){
    const bool ready=status_==QCoreApplication::translate("Scalar","Pronto para suas ideias");
    const auto next=resolveLocale(language(),displayLanguage());
    if(next!=localeName_){
        if(next=="en_US"){
            static const bool initialized=[] { initializeLanguages(); return true; }();
            Q_UNUSED(initialized)
            if(english_.isEmpty()&&!english_.load(":/translations/scalar_en.qm"))
                qWarning("English translations unavailable");
            QCoreApplication::installTranslator(&english_);
        }else if(!english_.isEmpty()) QCoreApplication::removeTranslator(&english_);
        localeName_=next;
        QLocale::setDefault(QLocale(next));
    }
    if(ready)status_=QCoreApplication::translate("Scalar","Pronto para suas ideias");
    emit languageChanged();
    emit commands_.changed();
}
}
