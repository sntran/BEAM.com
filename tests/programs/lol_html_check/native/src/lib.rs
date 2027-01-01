// lol_html with no call into Elixir: write() and finish() give the output
// in parts, and an element that a selector finds is a part too, before the
// bytes of its tag. lib/lol_html_check/rewriter.ex runs the handlers.
use lol_html::html_content::EndTag;
use lol_html::send::{Element, ElementContentHandlers, HtmlRewriter, Settings};
use lol_html::Selector;
use rustler::{Binary, Encoder, Env, Error, NifResult, OwnedBinary, Resource, ResourceArc, Term};
use std::borrow::Cow;
use std::sync::{Arc, Mutex};

mod atoms {
    rustler::atoms! { element, end_tag }
}

enum Part {
    Bytes(Vec<u8>),
    Element(usize, String, Vec<(String, String)>),
    EndTag(usize),
}

type Parts = Arc<Mutex<Vec<Part>>>;
type Sink = Box<dyn FnMut(&[u8]) + Send>;

struct Rewriter {
    parts: Parts,
    rewriter: Mutex<Option<HtmlRewriter<'static, Sink>>>,
}

#[rustler::resource_impl]
impl Resource for Rewriter {}

fn error(e: impl std::fmt::Display) -> Error {
    Error::RaiseTerm(Box::new(e.to_string()))
}

#[rustler::nif]
fn new(selectors: Vec<String>) -> NifResult<ResourceArc<Rewriter>> {
    let parts = Parts::default();
    let mut settings = Settings::new_send();
    for (id, selector) in selectors.iter().enumerate() {
        let selector: Selector = selector.parse().map_err(error)?;
        let p = parts.clone();
        let handler = move |el: &mut Element<'_, '_>| {
            let attributes = el.attributes().iter().map(|a| (a.name(), a.value())).collect();
            p.lock().unwrap().push(Part::Element(id, el.tag_name(), attributes));
            let p = p.clone();
            // A void element, such as br, has no end tag.
            let _ = el.on_end_tag(Box::new(move |_: &mut EndTag<'_>| {
                p.lock().unwrap().push(Part::EndTag(id));
                Ok(())
            }));
            Ok(())
        };
        let handlers = ElementContentHandlers::default().element(handler);
        settings = settings.append_element_content_handler((Cow::Owned(selector), handlers));
    }
    let p = parts.clone();
    let sink: Sink = Box::new(move |bytes| {
        if !bytes.is_empty() {
            p.lock().unwrap().push(Part::Bytes(bytes.to_vec()));
        }
    });
    let rewriter = Mutex::new(Some(HtmlRewriter::new(settings, sink)));
    Ok(ResourceArc::new(Rewriter { parts, rewriter }))
}

fn take<'a>(env: Env<'a>, parts: &Parts) -> Vec<Term<'a>> {
    std::mem::take(&mut *parts.lock().unwrap())
        .into_iter()
        .map(|part| match part {
            Part::Bytes(bytes) => {
                let mut binary = OwnedBinary::new(bytes.len());
                binary.as_mut_slice().copy_from_slice(&bytes);
                Binary::from_owned(binary, env).to_term(env)
            }
            Part::Element(id, tag, attributes) => (atoms::element(), id, tag, attributes).encode(env),
            Part::EndTag(id) => (atoms::end_tag(), id).encode(env),
        })
        .collect()
}

#[rustler::nif]
fn write<'a>(env: Env<'a>, r: ResourceArc<Rewriter>, chunk: Binary<'a>) -> NifResult<Vec<Term<'a>>> {
    let mut rewriter = r.rewriter.lock().unwrap();
    rewriter.as_mut().ok_or(Error::BadArg)?.write(chunk.as_slice()).map_err(error)?;
    Ok(take(env, &r.parts))
}

#[rustler::nif]
fn finish<'a>(env: Env<'a>, r: ResourceArc<Rewriter>) -> NifResult<Vec<Term<'a>>> {
    let rewriter = r.rewriter.lock().unwrap().take();
    rewriter.ok_or(Error::BadArg)?.end().map_err(error)?;
    Ok(take(env, &r.parts))
}

rustler::init!("Elixir.LolHtmlCheck.Native");
