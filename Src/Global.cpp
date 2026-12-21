//////////////////////////////////////////////////////////////////////////////////////////
//                                                                                      //
//  Globale Datenstrukturen                                                             //
//  _________________________________                                                   //
//                                                                                      //
//  Copyright (c) Reimar Grasbon                                                        //
//  SPDX-License-Identifier: BSD-2-Clause												//
//////////////////////////////////////////////////////////////////////////////////////////

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonObject>
#include <QJsonParseError>
#include <QDesktopServices>
#include <QEventLoop>
#include <QStyleOption>
#include "TypeDefs.h"
#include "Global.h"
#include "MainFrame.h"
#include "Settings.h"
#include "DeviceListPage.h"
#include "ServiceListPage.h"

//////////////////////////////////////////////////////////////////////////////////////////
//  evaluate(): Ermittelt den ganzzahligen Wert des angegebenen Terms. evaluate() ist   //
//  ----------  die rekursive Hilfsfunktion von evaluate(const QString&).               //
//                                                                                      //
//  Eingabe: · a: Zeiger auf das erste Zeichen der auszuwertenden Zeichenkette.         //
//           · b: Zeiger auf das erste Zeichen hinter der auszuwertenden Zeichenkette.  //
//  Ausgabe: Der ermittelte Wert oder INVALID, wenn der Term nicht ausgewertet werden   //
//           konnte.                                                                    //
//////////////////////////////////////////////////////////////////////////////////////////
static SInt32
evaluate(const char* a, const char* b)
{
    constexpr SInt64 MAX_VAL =  SInt64(0x7FFFFFFF); //  2147483647
    constexpr SInt64 MIN_VAL = -SInt64(0x7FFFFFFF); // -2147483647
    // Term von umgebende Leerzeichen freistellen
    while (a < b && (*a == ' ' || *a == '\t')) a++;
    while (b > a && (*(b - 1) == ' ' || *(b - 1) == '\t')) b--;
    if (a >= b) return INVALID;  // Leer
    // Operator mit niedrigster Priorität auf oberster Klammer-Ebene suchen
    const char* op = nullptr;
    int parenDepth = 0;
    const char* c = b;      // rechts beginnen
    while (c > a)
    {   c--;
        if (*c == ')')
        {   parenDepth++;
        }
        else if (*c == '(')
        {   parenDepth--;
            if (parenDepth < 0) return INVALID; // Zu viele öffnende Klammern
        }
        else if (parenDepth == 0)
        {   if (*c == '+' || *c == '-')
            {   // Auf binären Operator prüfen
                const char* prev = c;
                while (prev > a && (*(prev - 1) == ' ' || *(prev - 1) == '\t')) prev--;
                if (prev > a)
                {   char prevChar = *(prev - 1);
                    if (prevChar != '+' && prevChar != '-' && prevChar != '*' && prevChar != '/')
                    {   op = c;
                        break; // + und - haben niedrigste Priorität
                    }
                }
            }
            else if ((*c == '*' || *c == '/') && op == nullptr)
            {   op = c; // Erstes * oder / merken, aber weitersuchen, falls noch ein + oder - kommt
            }
        }
    }
    if (parenDepth != 0) return INVALID; // Unausgeglichene Klammerebenen
    // Binären Ausdruck auswerten
    if (op != nullptr)
    {   SInt32 x = evaluate(a, op);
        if (x == INVALID) return INVALID;
        SInt32 y = evaluate(op + 1, b);
        if (y == INVALID) return INVALID;
        SInt64 result = 0;
        switch (*op)
        {   case '+': result = SInt64(x) + y; break;
            case '-': result = SInt64(x) - y; break;
            case '*': result = SInt64(x) * y; break;
            case '/':
                if (y == 0) return INVALID;
                result = SInt64(x) / y;
                break;
            default:
                return INVALID;
        }
        if (result > MAX_VAL || result < MIN_VAL) return INVALID;
        return SInt32(result);
    }
    // Klammerausdruck "( ... )" auswerten
    if (*a == '(')
    {   if (*(b - 1) != ')') return INVALID;
        return evaluate(a + 1, b - 1);
    }
    // Unäres Vorzeichen am Anfang
    if (*a == '+' || *a == '-')
    {   bool isNegative = (*a == '-');
        a++;
        while (a < b && (*a == ' ' || *a == '\t')) a++;
        if (a >= b) return INVALID;
        SInt32 innerValue = evaluate(a, b);
        if (innerValue == INVALID) return INVALID;
        return isNegative ? -innerValue : innerValue;
    }
    // Zahl parsen (Dezimal oder Hex)
    SInt64 value = 0;
    {   int base = 10;
        if (b - a > 2 && *a == '0' && (*(a + 1) == 'x' || *(a + 1) == 'X'))
        {   base = 16;
            a += 2;
        }
        else if (*(b - 1) == 'h' || *(b - 1) == 'H')
        {   base = 16;
            b--;
        }
        if (a >= b) return INVALID; // Leeres "0x" oder "h"
        while (a < b)
        {   char ch = *a;
            int n;
            if      (              ch >= '0' && ch <= '9') n = ch - '0';
            else if (base == 16 && ch >= 'a' && ch <= 'f') n = 10 + ch - 'a';
            else if (base == 16 && ch >= 'A' && ch <= 'F') n = 10 + ch - 'A';
            else                                           return INVALID;
            value = value * base + n;
            if (value > MAX_VAL) return INVALID;
            a++;
        }
    }
    return SInt32(value);
}

//////////////////////////////////////////////////////////////////////////////////////////
static int
lineNumber(int position, const QByteArray& text)
{
    if (position < 0 || position >= text.length()) return INVALID;
    int line = 1;
    int i = 0;
    while (i < text.length() && position > 0)
    {   if( text[i] == '\r' )
        {   i++;
            if (i < text.length() && text[i] == '\n') i++;
            line++;
        }
        else if (text[i] == '\n')
        {   line++;
        }
        i++;
        position--;
    }
    return line;
}

//////////////////////////////////////////////////////////////////////////////////////////
namespace Global
{

//////////////////////////////////////////////////////////////////////////////////////////
void
connectToGateway(void)
{
    mainFrame().connectToGateway();
}

//////////////////////////////////////////////////////////////////////////////////////////
QStringList
translations(void)
{
    // Liste mit BCP47-Codes auf Basis der verfügbaren Übersetzungsdateien zusammenstellen
    QStringList list("en-US"); // Grundsprache Englisch (US) ist obligatorisch
    {   QDir dir(":Trans/");
        QStringList fileList = dir.entryList(QStringList("*.qm"));
        for (int i=0; i<fileList.count(); i++)
        {   QString code = fileList[i];
            int start  = sizeof("trans_")-1;
            int length = code.length()-(start+int(sizeof(".qm"))-1);
            code = code.mid(start, length);
            list.append(code);
        }
    }
    return list;
}

//////////////////////////////////////////////////////////////////////////////////////////
QLocale
toLocal(const QString& code, const QLocale& deflt)
{
    QStringList codeList = translations();
    for (int i=0; i<codeList.count(); i++)
    {   if (code == codeList[i]) return QLocale(code);
    }
    return deflt;
}

//////////////////////////////////////////////////////////////////////////////////////////
QString
toCode(const QLocale& locale)
{
    QString name = locale.name();
    return name.replace("_", "-");         // "de_DE" -> "de-DE"
}

//////////////////////////////////////////////////////////////////////////////////////////
void
updateLanguage(void)
{
    mainFrame().updateLanguage();
}

//////////////////////////////////////////////////////////////////////////////////////////
//                                                                                      //
//  Konvention bei Bezeichnung von Pfad-Segmenten:                                      //
//                                                                                      //
//    "/DirectoryA/DirectoryB/File.c"                                                   //
//     :           :        : :    :                                                    //
//     |---------------------------| → 'filePath':      "/DirectoryA/DirectoryB/File.c" //
//     :           :        : :    :                                                    //
//     |--------------------| :    : → 'directoryPath': "/DirectoryA/DirectoryB"        //
//                 :        : :    :                                                    //
//                 :        : |----| → 'fileName':      "File.c"                        //
//                 :        :                                                           //
//                 |--------|        → 'directoryName': "DirectoryB"                    //
//                                                                                      //
//                                                                                      //
//////////////////////////////////////////////////////////////////////////////////////////
bool
load(const QString& filePath, QByteArray& data)
{
    QString issue;
    return load(filePath, data, issue);
}

bool
load(const QString& filePath, QByteArray& data, QString& issue)
{
    data.clear();
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
    {   if (file.exists()) issue = QObject::tr("File open failure: \"%1\"").arg(filePath);
        else               issue = QObject::tr("No such file: \"%1\"").arg(filePath);
        return false;
    }
    if (file.size() > 0xFFFFFF)
    {   issue = QObject::tr("File size exceeds 16 Mib: \"%1\"")
                            .arg(QFileInfo(filePath).fileName());
        return false;
    }
    data = file.readAll();
    issue.clear();
    return true;
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
load(const QString& filePath, QString& text)
{
    QString issue;
    return load(filePath, text, issue);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
load(const QString& filePath, QString& text, QString& issue)
{
    QByteArray data;
    if (!load(filePath, data, issue)) return false;
    text = data;
    return true;
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
load(const QString& filePath, QJsonObject& jsonObject)
{
    QString issue;
    return load(filePath, jsonObject, issue);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
load(const QString& filePath, QJsonObject& jsonObject, QString& issue)
{
    jsonObject = QJsonObject();
    QByteArray data;
    if (!load(filePath, data, issue)) return false;
    if (!data.isEmpty())
    {   QJsonParseError error;
        QJsonDocument document = QJsonDocument::fromJson(data, &error);
        if (error.error != QJsonParseError::NoError)
        {   int lineNr = lineNumber(error.offset, data);
            if (lineNr == INVALID)
            {   issue = QObject::tr("JSON parsing failure: %1")
                                    .arg(error.errorString());
            }
            else
            {   issue = QObject::tr("JSON parsing failure near line %1: %2")
                                    .arg(lineNr)
                                    .arg(error.errorString());
            }
            return false;
        }
        jsonObject = document.object();
    }
    issue.clear();
    return true;
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
save(const QString& filePath, const QByteArray& data)
{
    QString issue;
    return save(filePath, data, issue);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
save(const QString& filePath, const QByteArray& data, QString& issue)
{
    QFile file(filePath);
    if (filePath.isEmpty())
    {   issue = QObject::tr("File write failure: Empty file name given");
        return false;
    }
    if (!file.open(QIODevice::WriteOnly))
    {   issue = QObject::tr("File open failure: \"%1\"").arg(filePath);
        return false;
    }
    if (file.write(data) != data.length())
    {   issue = QObject::tr("File write failure: \"%1\"").arg(filePath);
        return false;
    }
    issue.clear();
    return true;
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
save(const QString& filePath, const QString& text)
{
    QString issue;
    return save(filePath, text, issue);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
save(const QString& filePath, const QString& text, QString& issue)
{
    QByteArray data = text.toUtf8();
    return save(filePath, data, issue);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
save(const QString& filePath, const QJsonObject& jsonObject)
{
    QString issue;
    return save(filePath, jsonObject, issue);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
save(const QString& filePath, const QJsonObject& jsonObject, QString& issue)
{
    QJsonDocument document(jsonObject);
    QByteArray data = document.toJson();
    return save(filePath, data, issue);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
removeFile(const QString& filePath)
{
    return QFile::remove(filePath);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
copyFile(const QString& sourceFilePath, const QString& destinationFilePath)
{
    if (!pathExists(sourceFilePath)) return false;
    if (pathExists(destinationFilePath)) removeFile(destinationFilePath);
    return QFile::copy(sourceFilePath, destinationFilePath);
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
pathExists(const QString& path)
{
    return QFile(path).exists();
}

//////////////////////////////////////////////////////////////////////////////////////////
QStringList
directoryContent(const QString& directoryPath, const QString& filter)
{
    QStringList filterList;
    if (!filter.isEmpty()) filterList.append(filter);
    QDir directory(directoryPath);
    return directory.entryList(filterList, QDir::Files, QDir::Name);
}

//////////////////////////////////////////////////////////////////////////////////////////
//  evaluate(): Ermittelt den ganzzahligen Wert des angegebenen Ausdrucks. Als Eingabe  //
//  ----------  akzeptiert die Funktion ganze Dezimal- oder Hexadezimalzahlen, zweitere //
//  müssen durch ein 'h'-Postfix oder durch den C-Präfix "0x" gekennzeichnet sein. Als  //
//  Operationen stehen die vier Grundrechenarten ('+', '-' '*' und '/') zur Verfügung.  //
//                                                                                      //
//      Beispiel:                                                                       //
//                                                                                      //
//      int result = evaluate("((1)+4*0x64)*(3h)/(5-+(4))"); // = 1203                  //
//                                                                                      //
//  Eingabe: · expression: Der auszuwertende Ausdruck.                                  //
//  Ausgabe: Der ermittelte Wert aus dem Interval ±2147483647 oder INVALID, wenn der    //
//           Ausdruck nicht ausgewertet werden konnte.                                  //
//////////////////////////////////////////////////////////////////////////////////////////
SInt32
evaluate(const QString& expression)
{
    QByteArray string = expression.toLatin1().data();
    const char* a = string.constData();
    const char* b = string.constData() + string.length();
    return ::evaluate(a, b);
}

//////////////////////////////////////////////////////////////////////////////////////////
QString
jsonLanguageEntry(const QJsonValue& jsonValue, bool languageFallback)
{
    if (jsonValue.isString()) return QJsonValue(jsonValue).toString();
    QJsonObject jsonObject = jsonValue.toObject();
    if( jsonObject.isEmpty() ) return QString();
    QString cc = toCode(settings().locale).first(2); // "de_DE" -> "de"
    if (jsonObject.contains(cc)) return jsonObject.value(cc).toString();
    if (languageFallback || settings().allowLanguageFallback)
    {   // Alternative Übersetzung anzeigen, wenn Eintrag in der Sprache nicht verfügbar
        QJsonObject::const_iterator it = jsonObject.constBegin();
        if (it != jsonObject.constEnd()) return it.value().toString();
    }
    return QString("[%1] %2").arg(cc, QObject::tr("n.a."));
}

//////////////////////////////////////////////////////////////////////////////////////////
void
doMainLoop(void)
{
    QEventLoop  eventLoop;
    QTimer      timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &eventLoop, &QEventLoop::quit);
    timer.start(10);
    eventLoop.exec();
    timer.stop();
}

//////////////////////////////////////////////////////////////////////////////////////////
QString
mapFileNameFor(const Cy4ApplicationType& type)
{
    if (!type.isValid()) return QString();
    return QString("%1.json").arg(type.toText());
}

//////////////////////////////////////////////////////////////////////////////////////////
QString
mapFilePathFor(const Cy4ApplicationType& type)
{
    if (!type.isValid()) return QString();
    QString directoryPath = settings().localServiceMapsDirectoryPath;
    QString fileName   = mapFileNameFor(type);
    return QString("%1/%2").arg(directoryPath, fileName);
}

//////////////////////////////////////////////////////////////////////////////////////////
QString
mapFileUrlFor(const Cy4ApplicationType& type)
{
    if (!type.isValid()) return QString();
    return QString("%1/%2/%3/%4").arg(settings().onlineResourcesUrl,
                                      CFG::ToolDataDirectoryName,
                                      CFG::ServiceMapsDirectoryName,
                                      Global::mapFileNameFor(type));
}

//////////////////////////////////////////////////////////////////////////////////////////
bool
openFileInEditor(const QString& filePath, QString* issue)
{
    QUrl url(QString("file:///%1").arg(filePath));
    if( !url.isValid() )
    {   if (issue != nullptr) *issue = QObject::tr("Invalid URL %1").arg(url.toString());
        return false;
    }
    if( !QDesktopServices::openUrl(url) )
    {   QString suffix = QFileInfo(filePath).suffix();
        if (issue != nullptr) *issue = QObject::tr("No application found for file type "
                                                   "\"*.%1\".").arg(suffix);
        return false;
    }
    if (issue != nullptr) issue->clear();
    return true;
}

//////////////////////////////////////////////////////////////////////////////////////////
QString
print(Service::Access access)
{
    QString text;
    switch (access)
    {   case Service::ReadOnly:  text = "R";  break;
        case Service::WriteOnly: text = "W";  break;
        case Service::ReadWrite: text = "RW"; break;
        default:                 text = "?";
    }
    return text;
}

//////////////////////////////////////////////////////////////////////////////////////////
const Cy4Device*
currentDevice(void)
{
    DeviceListPage* deviceListPage = qobject_cast<DeviceListPage*>(mainFrame().page(Page::DeviceList));
    return deviceListPage->currentDevice();
}

//////////////////////////////////////////////////////////////////////////////////////////
const Service*
currentService(void)
{
    ServiceListPage* serviceListPage = qobject_cast<ServiceListPage*>(mainFrame().page(Page::ServiceList));
    return serviceListPage->currentService();
}

//////////////////////////////////////////////////////////////////////////////////////////
// Platzbedarf von <text> abschätzen [Pixels]
//////////////////////////////////////////////////////////////////////////////////////////
int
calculateWidthFor(const QString& text, const QLineEdit* lineEdit)
{
    QFontMetrics metric(lineEdit->font());
    int textWidth = metric.horizontalAdvance(text);
    QStyleOptionFrame option;
    option.lineWidth = lineEdit->style()->pixelMetric(QStyle::PM_DefaultFrameWidth);
    int width = CFG::QLineEditHorizontalPading*2 + textWidth + 2*option.lineWidth;
    return qBound(16, width, 500);
}

//////////////////////////////////////////////////////////////////////////////////////////
// Erzeugt eine Zeichenkette, die der Zahl <value> mit <precision> Nachkommastellen
// entspricht
QString
createMeasurementTextFor(double value, int precision)
{
    if (value == -qInf() || value == +qInf()) value = 88888.8888; // Ersatzwert
    QString text = QString::number(value, 'f', precision);
    for (int i=0; i<text.length(); i++) if( text[i].isDigit() ) text[i] = '8';
    return text;
}

//////////////////////////////////////////////////////////////////////////////////////////
} // namespace Global
