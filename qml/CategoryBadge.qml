import QtQuick
import Reviewnicorn.Core

// The category the AI gave a file.
Badge {
    property string category
    property string emphasis: "normal"
    readonly property var symbols: ({ risky: "triangle-alert", important: "star", routine: "circle", trivial: "circle-minus" })

    text: Helpers.categoryLabel(category)
    icon: symbols[category] || "circle"
    tint: Theme.category(category)
    fontSize: emphasis === "low" ? 10 : 11
    Tip { text: Helpers.categoryHelp(parent.category) }
}
