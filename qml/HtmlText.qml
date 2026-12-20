import QtQuick
import Reviewnicorn.Core

// GitHub-rendered HTML (descriptions, comments) as selectable text. Links open in the browser.
TextEdit {
    id: root
    property string html

    readOnly: true
    selectByMouse: true
    textFormat: TextEdit.RichText
    wrapMode: TextEdit.Wrap
    color: Theme.text
    selectionColor: Theme.textSelection
    selectedTextColor: Theme.text
    font.pixelSize: 13
    // The colours of links and code are written into the text, so it is made again when the theme changes.
    text: (Theme.dark, Helpers.html(html))
    onLinkActivated: (link) => Helpers.openUrl(link)

    HoverHandler {
        cursorShape: root.hoveredLink ? Qt.PointingHandCursor : Qt.IBeamCursor
    }
}
