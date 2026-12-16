#include <QCoreApplication>
#include "CommandShortcuts.h"
#include "persistence/Library.h"
#include <QJsonDocument>
#include <QKeySequence>
namespace scalar {
QString CommandShortcuts::Definition::displayLabel() const {
    const auto text=QCoreApplication::translate("Scalar",label.toUtf8());
    return id.startsWith("color")?text.arg(id.mid(5)):text;
}
CommandShortcuts::CommandShortcuts(QObject* parent):QObject(parent){
    const auto add=[&](QString id,QString label,QString category,QStringList keys){definitions_.append({id,label,category,keys});bindings_.insert(id,keys);};
    add("new","Novo quadro","Aplicativo",{"Ctrl+N"});
    add("open","Importar quadro","Aplicativo",{"Ctrl+O"});
    add("fullscreen","Tela cheia","Aplicativo",{"F11"});
    add("commands","Paleta de comandos","Aplicativo",{"Ctrl+Shift+P"});
    add("save","Salvar quadro","Arquivo",{"Ctrl+S"});
    add("saveAs","Salvar quadro como","Arquivo",{"Ctrl+Shift+S"});
    add("undo","Desfazer","Edição do quadro",{"Ctrl+Z"});
    add("redo","Refazer","Edição do quadro",{"Ctrl+Shift+Z"});
    add("copy","Copiar seleção","Edição do quadro",{"Ctrl+C"});
    add("cut","Recortar seleção","Edição do quadro",{"Ctrl+X"});
    add("paste","Colar","Edição do quadro",{"Ctrl+V"});
    add("delete","Excluir seleção ou instrumento","Edição do quadro",{"Delete"});
    add("duplicate","Duplicar seleção","Edição do quadro",{"Ctrl+D"});
    add("layerUp","Trazer seleção para frente","Edição do quadro",{"Ctrl+Up"});
    add("layerDown","Enviar seleção para trás","Edição do quadro",{"Ctrl+Down"});
    add("select","Selecionar","Ferramentas",{"V"});
    add("pen","Caneta","Ferramentas",{"P"});
    add("marker","Marcador","Ferramentas",{"M"});
    add("eraser","Borracha","Ferramentas",{"E"});
    add("hand","Mover quadro enquanto segura","Ferramentas",{"H"});
    add("smoothCurve","Suavizar curva sem reconhecer forma enquanto segura","Ferramentas",{"S"});
    add("text","Texto e equações","Ferramentas",{"T"});
    add("eraserIncrease","Aumentar borracha","Ferramentas",{"+","]"});
    add("eraserDecrease","Diminuir borracha","Ferramentas",{"-","["});
    for(int i=1;i<=7;++i)add("color"+QString::number(i),"Selecionar cor %1","Cores da caneta e marcador",{QString::number(i)});
    add("previousPage","Página anterior","Páginas",{"Ctrl+PgUp"});
    add("nextPage","Próxima página","Páginas",{"Ctrl+PgDown"});
    add("textBold","Negrito","Texto",{"Ctrl+B"});
    add("textItalic","Itálico","Texto",{"Ctrl+I"});
    add("textFinish","Concluir edição de texto","Texto",{"Ctrl+Return","Ctrl+Enter"});
}
QString CommandShortcuts::normalized(const QString& sequence) const {
    return QKeySequence::fromString(sequence,QKeySequence::PortableText).toString(QKeySequence::PortableText);
}
QString CommandShortcuts::capture(int key,int modifiers) const {
    if(key==Qt::Key_unknown||key==Qt::Key_Shift||key==Qt::Key_Control||key==Qt::Key_Alt||key==Qt::Key_Meta||key==Qt::Key_AltGr)return {};
    auto mods=Qt::KeyboardModifiers(modifiers)&(Qt::ShiftModifier|Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier);
    if(key==Qt::Key_Plus)mods&=~Qt::ShiftModifier;
    return QKeySequence(QKeyCombination(mods,Qt::Key(key))).toString(QKeySequence::PortableText);
}
QString CommandShortcuts::validation(const QString& sequence) const {
    if(sequence.isEmpty())return {};
    const auto key=QKeySequence::fromString(sequence,QKeySequence::PortableText);
    if(key.count()!=1||key[0].key()==Qt::Key_unknown)return QCoreApplication::translate("Scalar", "Use uma tecla ou uma combinação de teclas pressionadas juntas.");
    const auto value=key[0];
    if(value.keyboardModifiers()==Qt::NoModifier && (value.key()==Qt::Key_Return||value.key()==Qt::Key_Enter||value.key()==Qt::Key_Backspace||value.key()==Qt::Key_Up||value.key()==Qt::Key_Down||value.key()==Qt::Key_Left||value.key()==Qt::Key_Right||value.key()==Qt::Key_Home||value.key()==Qt::Key_End||value.key()==Qt::Key_PageUp||value.key()==Qt::Key_PageDown))
        return QCoreApplication::translate("Scalar", "Essa tecla é reservada à navegação ou à edição de texto.");
    if(value.keyboardModifiers().testFlag(Qt::MetaModifier)||value.key()==Qt::Key_Escape||value.key()==Qt::Key_Tab||value.key()==Qt::Key_Backtab||value.key()==Qt::Key_Space||value.key()==Qt::Key_Shift||value.key()==Qt::Key_Control||value.key()==Qt::Key_Alt||value.key()==Qt::Key_Meta)
        return QCoreApplication::translate("Scalar", "Essa tecla é reservada à navegação ou aos gestos do aplicativo.");
    for(const auto& reserved:QStringList{"Alt+F4","Alt+Tab","Ctrl+Alt+Delete","Alt+V","Alt+S","Ctrl+A"})if(key==QKeySequence::fromString(reserved,QKeySequence::PortableText))return QCoreApplication::translate("Scalar", "Essa combinação é reservada ao sistema, aos menus ou à edição de texto.");
    return {};
}
QString CommandShortcuts::conflict(const QString& id,const QString& sequence) const {
    bool known=false;for(const auto& entry:definitions_)if(entry.id==id){known=true;break;}
    if(!known)return QCoreApplication::translate("Scalar", "Comando desconhecido.");
    const auto candidate=normalized(sequence);
    if(!sequence.isEmpty()&&candidate.isEmpty())return QCoreApplication::translate("Scalar", "Atalho inválido.");
    const auto error=validation(candidate);if(!error.isEmpty())return error;
    if(candidate.isEmpty())return {};
    for(const auto& entry:definitions_)if(entry.id!=id)for(const auto& binding:bindings_.value(entry.id).toStringList())
        if(normalized(binding)==candidate)return QCoreApplication::translate("Scalar", "Esse atalho já está em uso por “")+entry.displayLabel()+QCoreApplication::translate("Scalar", "”. Escolha outra combinação.");
    return {};
}
QString CommandShortcuts::setShortcut(const QString& id,const QString& sequence){
    const auto error=conflict(id,sequence);if(!error.isEmpty())return error;
    bindings_[id]=sequence.isEmpty()?QStringList{}:QStringList{normalized(sequence)};
    persist();emit changed();return {};
}
void CommandShortcuts::resetDefaults(){
    for(const auto& entry:definitions_)bindings_[entry.id]=entry.keys;
    persist();emit changed();
}
void CommandShortcuts::persist(){if(library_)library_->setSetting("commandShortcuts",QString::fromUtf8(QJsonDocument::fromVariant(bindings_).toJson(QJsonDocument::Compact)));}
void CommandShortcuts::load(Library* library){
    library_=library;
    for(const auto& entry:definitions_)bindings_[entry.id]=entry.keys;
    const auto defaults=bindings_;
    const auto saved=QJsonDocument::fromJson(library_->setting("commandShortcuts").toString().toUtf8()).toVariant().toMap();
    for(const auto& entry:definitions_)if(saved.contains(entry.id)){
        QStringList keys;for(const auto& key:saved[entry.id].toList()){const auto text=key.toString();if(text.isEmpty()||!validation(text).isEmpty()){bindings_=defaults;return;}keys.append(normalized(text));}
        bindings_[entry.id]=keys;
    }
    for(const auto& entry:definitions_)for(const auto& key:bindings_.value(entry.id).toStringList())if(!conflict(entry.id,key).isEmpty()){bindings_=defaults;return;}
}
QString CommandShortcuts::describe(const QString& id) const {
    QStringList labels;for(const auto& key:bindings_.value(id).toStringList())labels.append(QKeySequence::fromString(key,QKeySequence::PortableText).toString(QKeySequence::NativeText));
    return labels.isEmpty()?QCoreApplication::translate("Scalar", "Sem atalho"):labels.join(" / ");
}
QVariantMap CommandShortcuts::labels() const {
    QVariantMap result;for(const auto& entry:definitions_)result[entry.id]=describe(entry.id);return result;
}
bool CommandShortcuts::matches(const QString& id,int key,int modifiers) const {
    const auto sequence=capture(key,modifiers);return !sequence.isEmpty()&&bindings_.value(id).toStringList().contains(sequence);
}
QVariantList CommandShortcuts::entries() const {
    QVariantList result;
    for(const auto& entry:definitions_)result.append(QVariantMap{{"id",entry.id},{"label",entry.displayLabel()},{"category",QCoreApplication::translate("Scalar",entry.category.toUtf8())},{"shortcut",describe(entry.id)},{"editable",true}});
    const auto gesture=[&](QString id,QString label,QString keys){result.append(QVariantMap{{"id",id},{"label",label},{"category",QCoreApplication::translate("Scalar", "Gestos e navegação")},{"shortcut",keys},{"editable",false}});};
    gesture("cancel",QCoreApplication::translate("Scalar", "Cancelar ação ou fechar painel"),"Esc");
    gesture("pan",QCoreApplication::translate("Scalar", "Mover quadro durante o desenho"),QCoreApplication::translate("Scalar", "Espaço + arrastar"));
    gesture("shift",QCoreApplication::translate("Scalar", "Adicionar à seleção, ajustar ângulos ou traço reconhecido"),"Shift");
    gesture("fill",QCoreApplication::translate("Scalar", "Preencher região fechada com marcador"),QCoreApplication::translate("Scalar", "Ctrl + clique"));
    gesture("wheel",QCoreApplication::translate("Scalar", "Rolar o quadro"),QCoreApplication::translate("Scalar", "Ctrl + roda do mouse"));
    gesture("horizontalWheel",QCoreApplication::translate("Scalar", "Rolar o quadro horizontalmente"),QCoreApplication::translate("Scalar", "Alt + roda do mouse"));
    gesture("zoomWheel",QCoreApplication::translate("Scalar", "Aumentar ou diminuir zoom"),QCoreApplication::translate("Scalar", "Roda do mouse"));
    gesture("textNative",QCoreApplication::translate("Scalar", "Selecionar tudo em campos de texto"),"Ctrl+A");
    gesture("focus",QCoreApplication::translate("Scalar", "Navegar entre controles"),"Tab / Shift+Tab");
    gesture("textSelection",QCoreApplication::translate("Scalar", "Navegar e selecionar no texto"),QCoreApplication::translate("Scalar", "Setas / Shift + setas"));
    gesture("confirm",QCoreApplication::translate("Scalar", "Confirmar campo ou ativar botão"),"Enter");
    return result;
}
}
