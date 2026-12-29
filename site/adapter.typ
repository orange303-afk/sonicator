#let rule = black
#let muted = black
#let tint = white
#let grid(..args) = args.pos().join([ ])
#let section(title) = heading(level: 2, title)
#let chapter(number,title,lead:none,inthis:(),body) = {
 heading(level:1,title)
 html.elem("div",attrs:(class:"lead"),lead)
 if inthis.len()>0 {list(..inthis)}
 body
}
#let box-note(label,body) = html.elem("aside",attrs:(class:label),[ *#label* #body ])
#let note = box-note.with("Note")
#let tip = box-note.with("Tip")
#let warning = box-note.with("Warning")
#let keys(..args) = html.elem("kbd",args.pos().join(" + "))
#let image(path,width:auto) = html.elem("img",attrs:(src:path,alt:""))
#let shot(path,caption,width:auto,inset:auto) = html.elem("figure",image(path)+html.elem("figcaption",caption))
#let plate = shot
#let cell(c) = if type(c)==str {eval(c,mode:"markup")} else {c}
#let data-table(header:(),rows:(),widths:auto) = html.elem("table",{
 html.elem("thead",html.elem("tr",header.map(c=>html.elem("th",cell(c))).join()))
 html.elem("tbody",rows.map(row=>html.elem("tr",row.map(c=>html.elem("td",cell(c))).join())).join())
})
